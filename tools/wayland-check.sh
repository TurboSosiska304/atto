#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <boot-image.iso>" >&2
  exit 2
fi

image=$1
fixture=${WAYLAND_FIXTURE:-$(dirname "$0")/../tests/fixtures/wayland.ppm}
serial=$(mktemp)
monitor=$(mktemp)
screenshot=$(mktemp --suffix=.ppm)

cleanup() {
  rm -f "$serial" "$monitor" "$screenshot"
}
trap cleanup EXIT HUP INT TERM

if ! qemu-system-x86_64 -device help 2>&1 | grep -q "virtio-gpu"; then
  echo "wayland-check: QEMU has no virtio-gpu device" >&2
  exit 1
fi

if [ ! -f "$fixture" ]; then
  echo "wayland-check: missing fixture: $fixture" >&2
  echo "wayland-check: run tools/wayland-refresh.sh on a virtio-gpu QEMU host" >&2
  exit 1
fi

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
  # start compositor
  printf 'sendkey w\n'; sleep 0.1
  printf 'sendkey l\n'; sleep 0.1
  printf 'sendkey shift-minus\n'; sleep 0.1
  printf 'sendkey c\n'; sleep 0.1
  printf 'sendkey o\n'; sleep 0.1
  printf 'sendkey m\n'; sleep 0.1
  printf 'sendkey p\n'; sleep 0.1
  printf 'sendkey o\n'; sleep 0.1
  printf 'sendkey s\n'; sleep 0.1
  printf 'sendkey i\n'; sleep 0.1
  printf 'sendkey t\n'; sleep 0.1
  printf 'sendkey o\n'; sleep 0.1
  printf 'sendkey r\n'; sleep 0.1
  printf 'sendkey spc\n'; sleep 0.1
  printf 'sendkey shift-7\n'; sleep 0.1
  printf 'sendkey ret\n'
  i=0
  while [ "$i" -lt 20 ]; do
    if grep -q "wl: compositor ready" "$serial" 2>/dev/null; then
      break
    fi
    sleep 1
    i=$((i + 1))
  done
  # start image viewer
  printf 'sendkey w\n'; sleep 0.1
  printf 'sendkey l\n'; sleep 0.1
  printf 'sendkey shift-minus\n'; sleep 0.1
  printf 'sendkey v\n'; sleep 0.1
  printf 'sendkey i\n'; sleep 0.1
  printf 'sendkey e\n'; sleep 0.1
  printf 'sendkey w\n'; sleep 0.1
  printf 'sendkey spc\n'; sleep 0.1
  printf 'sendkey slash\n'; sleep 0.1
  printf 'sendkey s\n'; sleep 0.1
  printf 'sendkey h\n'; sleep 0.1
  printf 'sendkey a\n'; sleep 0.1
  printf 'sendkey r\n'; sleep 0.1
  printf 'sendkey e\n'; sleep 0.1
  printf 'sendkey slash\n'; sleep 0.1
  printf 'sendkey s\n'; sleep 0.1
  printf 'sendkey a\n'; sleep 0.1
  printf 'sendkey m\n'; sleep 0.1
  printf 'sendkey p\n'; sleep 0.1
  printf 'sendkey l\n'; sleep 0.1
  printf 'sendkey e\n'; sleep 0.1
  printf 'sendkey dot\n'; sleep 0.1
  printf 'sendkey p\n'; sleep 0.1
  printf 'sendkey p\n'; sleep 0.1
  printf 'sendkey m\n'; sleep 0.1
  printf 'sendkey spc\n'; sleep 0.1
  printf 'sendkey shift-7\n'; sleep 0.1
  printf 'sendkey ret\n'
  i=0
  while [ "$i" -lt 20 ]; do
    if grep -q "wl_view: ready" "$serial" 2>/dev/null; then
      break
    fi
    sleep 1
    i=$((i + 1))
  done
  # start terminal (foreground)
  printf 'sendkey w\n'; sleep 0.1
  printf 'sendkey l\n'; sleep 0.1
  printf 'sendkey shift-minus\n'; sleep 0.1
  printf 'sendkey t\n'; sleep 0.1
  printf 'sendkey e\n'; sleep 0.1
  printf 'sendkey r\n'; sleep 0.1
  printf 'sendkey m\n'; sleep 0.1
  printf 'sendkey ret\n'
  i=0
  while [ "$i" -lt 20 ]; do
    if grep -q "wl_term: ready" "$serial" 2>/dev/null; then
      break
    fi
    sleep 1
    i=$((i + 1))
  done
  sleep 1
  # inject key through PS/2 path
  printf 'sendkey a\n'
  i=0
  while [ "$i" -lt 10 ]; do
    if grep -q "wl_term: key a" "$serial" 2>/dev/null; then
      break
    fi
    sleep 1
    i=$((i + 1))
  done
  sleep 1
  printf 'screendump %s\n' "$screenshot"
  sleep 2
  printf 'quit\n'
} | timeout 120 qemu-system-x86_64 \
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
  "wl: compositor ready" \
  "wl_view: ready" \
  "wl_term: ready" \
  "wl_term: key a"; do
  if ! grep -q "$marker" "$serial"; then
    echo "wayland-check: missing serial marker: $marker" >&2
    cat "$serial" >&2
    exit 1
  fi
done

if [ ! -s "$screenshot" ]; then
  echo "wayland-check: screendump was not created" >&2
  cat "$monitor" >&2
  cat "$serial" >&2
  exit 1
fi

python3 - "$screenshot" "$fixture" <<'PY'
import sys

def load(path):
    data = open(path, 'rb').read()
    parts = data.split(b'\n', 3)
    if len(parts) != 4 or parts[0] != b'P6':
        raise SystemExit('not a P6 PPM: %s' % path)
    w, h = map(int, parts[1].split())
    maxv = int(parts[2])
    if maxv != 255:
        raise SystemExit('unexpected maxval: %s' % path)
    pix = parts[3]
    return w, h, pix

sw, sh, sp = load(sys.argv[1])
fw, fh, fp = load(sys.argv[2])
if (sw, sh) != (fw, fh):
    raise SystemExit('size mismatch: shot=%dx%d fixture=%dx%d' % (sw, sh, fw, fh))

# Compare deterministic region: top bar and terminal area.
# Region covers compositor banner (0,0)-(400,24) and terminal window (40,40)-(360,120)
regions = [((0, 0), (400, 24)), ((40, 40), (360, 120))]
bad = 0
total = 0
for (x0, y0), (x1, y1) in regions:
    for y in range(y0, min(y1, sh)):
        for x in range(x0, min(x1, sw)):
            i = (y * sw + x) * 3
            total += 1
            for c in range(3):
                if abs(sp[i + c] - fp[i + c]) > 16:
                    bad += 1
                    break
if bad > 0:
    raise SystemExit('pixel mismatch: %d/%d pixels differ beyond tolerance' % (bad, total))
print('wayland-check: pixel verification ok (%dx%d, regions=%d, checked=%d)' % (sw, sh, len(regions), total))
PY

echo "wayland-check: passed"
