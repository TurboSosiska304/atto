#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <boot-image.iso>" >&2
  echo "regenerates tests/fixtures/wayland.ppm; review before committing" >&2
  exit 2
fi

image=$1
fixture=$(dirname "$0")/../tests/fixtures/wayland.ppm
serial=$(mktemp)
monitor=$(mktemp)
screenshot=$(mktemp --suffix=.ppm)

cleanup() {
  rm -f "$serial" "$monitor" "$screenshot"
}
trap cleanup EXIT HUP INT TERM

if ! qemu-system-x86_64 -device help 2>&1 | grep -q "virtio-gpu"; then
  echo "wayland-refresh: QEMU has no virtio-gpu device" >&2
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
  printf 'sendkey w\n'; sleep 0.1; printf 'sendkey l\n'; sleep 0.1
  printf 'sendkey shift-minus\n'; sleep 0.1; printf 'sendkey c\n'; sleep 0.1
  printf 'sendkey o\n'; sleep 0.1; printf 'sendkey m\n'; sleep 0.1
  printf 'sendkey p\n'; sleep 0.1; printf 'sendkey o\n'; sleep 0.1
  printf 'sendkey s\n'; sleep 0.1; printf 'sendkey i\n'; sleep 0.1
  printf 'sendkey t\n'; sleep 0.1; printf 'sendkey o\n'; sleep 0.1
  printf 'sendkey r\n'; sleep 0.1; printf 'sendkey spc\n'; sleep 0.1
  printf 'sendkey shift-7\n'; sleep 0.1; printf 'sendkey ret\n'
  i=0; while [ "$i" -lt 20 ]; do grep -q "wl: compositor ready" "$serial" 2>/dev/null && break; sleep 1; i=$((i+1)); done
  printf 'sendkey w\n'; sleep 0.1; printf 'sendkey l\n'; sleep 0.1
  printf 'sendkey shift-minus\n'; sleep 0.1; printf 'sendkey v\n'; sleep 0.1
  printf 'sendkey i\n'; sleep 0.1; printf 'sendkey e\n'; sleep 0.1
  printf 'sendkey w\n'; sleep 0.1; printf 'sendkey spc\n'; sleep 0.1
  printf 'sendkey slash\n'; sleep 0.1; printf 'sendkey s\n'; sleep 0.1
  printf 'sendkey h\n'; sleep 0.1; printf 'sendkey a\n'; sleep 0.1
  printf 'sendkey r\n'; sleep 0.1; printf 'sendkey e\n'; sleep 0.1
  printf 'sendkey slash\n'; sleep 0.1; printf 'sendkey s\n'; sleep 0.1
  printf 'sendkey a\n'; sleep 0.1; printf 'sendkey m\n'; sleep 0.1
  printf 'sendkey p\n'; sleep 0.1; printf 'sendkey l\n'; sleep 0.1
  printf 'sendkey e\n'; sleep 0.1; printf 'sendkey dot\n'; sleep 0.1
  printf 'sendkey p\n'; sleep 0.1; printf 'sendkey p\n'; sleep 0.1
  printf 'sendkey m\n'; sleep 0.1; printf 'sendkey spc\n'; sleep 0.1
  printf 'sendkey shift-7\n'; sleep 0.1; printf 'sendkey ret\n'
  i=0; while [ "$i" -lt 20 ]; do grep -q "wl_view: ready" "$serial" 2>/dev/null && break; sleep 1; i=$((i+1)); done
  printf 'sendkey w\n'; sleep 0.1; printf 'sendkey l\n'; sleep 0.1
  printf 'sendkey shift-minus\n'; sleep 0.1; printf 'sendkey t\n'; sleep 0.1
  printf 'sendkey e\n'; sleep 0.1; printf 'sendkey r\n'; sleep 0.1
  printf 'sendkey m\n'; sleep 0.1; printf 'sendkey ret\n'
  i=0; while [ "$i" -lt 20 ]; do grep -q "wl_term: ready" "$serial" 2>/dev/null && break; sleep 1; i=$((i+1)); done
  sleep 1
  printf 'sendkey a\n'
  i=0; while [ "$i" -lt 10 ]; do grep -q "wl_term: key a" "$serial" 2>/dev/null && break; sleep 1; i=$((i+1)); done
  sleep 1
  printf 'screendump %s\n' "$screenshot"
  sleep 2
  printf 'quit\n'
} | timeout 120 qemu-system-x86_64 \
  -M q35 -accel tcg -cpu max -smp 1 -m 2G \
  -cdrom "$image" -boot d \
  -device virtio-gpu-pci -vga none \
  -serial "file:$serial" -monitor stdio -display none -no-reboot >"$monitor" 2>&1 || true

for marker in "wl: compositor ready" "wl_view: ready" "wl_term: ready" "wl_term: key a"; do
  if ! grep -q "$marker" "$serial"; then
    echo "wayland-refresh: missing marker: $marker" >&2
    cat "$serial" >&2
    exit 1
  fi
done

mkdir -p "$(dirname "$fixture")"
cp "$screenshot" "$fixture"
echo "wayland-refresh: wrote $fixture"
echo "wayland-refresh: REVIEW the image before committing"
