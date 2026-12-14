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

wait_for_marker() {
  marker=$1
  timeout_secs=$2
  i=0
  while [ "$i" -lt "$timeout_secs" ]; do
    if grep -q "$marker" "$serial" 2>/dev/null; then
      return 0
    fi
    sleep 1
    i=$((i + 1))
  done
  return 1
}

{
  sleep 3
  wait_for_marker "atto# " 40 || true

  # start compositor in demo mode (foreground; spawns wl_view and wl_term)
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
  printf 'sendkey d\n'; sleep 0.1
  printf 'sendkey e\n'; sleep 0.1
  printf 'sendkey m\n'; sleep 0.1
  printf 'sendkey o\n'; sleep 0.1
  printf 'sendkey ret\n'

  wait_for_marker "wl: compositor ready" 30 || true
  wait_for_marker "wl_view: ready" 30 || true
  wait_for_marker "wl_term: ready" 30 || true
  wait_for_marker "wl: focus wl_term" 20 || true
  sleep 1

  # focus switch: Tab moves focus to wl_view
  printf 'sendkey tab\n'
  wait_for_marker "wl: focus wl_view" 10 || true
  sleep 1

  # focus switch back: Tab moves focus to wl_term
  printf 'sendkey tab\n'
  wait_for_marker "wl: focus wl_term" 10 || true
  sleep 1

  # deliver key to focused client (wl_term)
  printf 'sendkey a\n'
  wait_for_marker "wl_term: key a" 10 || true
  sleep 1

  printf 'screendump %s\n' "$screenshot"
  sleep 2
  printf 'quit\n'
} | timeout 150 qemu-system-x86_64 \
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
  "wl: focus wl_view" \
  "wl: focus wl_term" \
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
    return w, h, parts[3]

sw, sh, sp = load(sys.argv[1])
fw, fh, fp = load(sys.argv[2])
if (sw, sh) != (fw, fh):
    raise SystemExit('size mismatch: shot=%dx%d fixture=%dx%d' % (sw, sh, fw, fh))

# Deterministic regions: banner + both window slots.
regions = [((0, 0), (700, 32)), ((38, 26), (342, 242)), ((358, 26), (662, 242))]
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

# The fixture comparison alone would accept a frame with empty slots if the
# fixture were regenerated blank. Require real client pixels in both windows.
def region_pixels(sp, w, x0, y0, x1, y1):
    for y in range(y0, min(y1, sh)):
        for x in range(x0, min(x1, w)):
            i = (y * w + x) * 3
            yield sp[i], sp[i + 1], sp[i + 2]

viewer = list(region_pixels(sp, sw, 38, 26, 342, 242))
term = list(region_pixels(sp, sw, 358, 26, 662, 242))

red = sum(1 for r, g, b in viewer if r > 200 and g < 80 and b < 80)
green = sum(1 for r, g, b in viewer if g > 200 and r < 80 and b < 80)
focus_border = sum(1 for r, g, b in term
                   if abs(r - 160) < 24 and g > 230 and abs(b - 160) < 24)
term_text = sum(1 for r, g, b in term if r > 180 and g > 180 and b > 180)
if red < 200 or green < 200:
    raise SystemExit('wayland-check: viewer window is blank '
                     '(red=%d green=%d)' % (red, green))
if focus_border < 100 or term_text < 20:
    raise SystemExit('wayland-check: terminal window is blank '
                     '(border=%d text=%d)' % (focus_border, term_text))
print('wayland-check: visible windows ok '
      '(viewer red=%d green=%d, term border=%d text=%d)' %
      (red, green, focus_border, term_text))
print('wayland-check: pixel verification ok '
      '(%dx%d, regions=%d, checked=%d)' %
      (sw, sh, len(regions), total))
PY

echo "wayland-check: passed"
