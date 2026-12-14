#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

# Exercise the Wayland pointer path: click-to-focus, drag-to-move and
# xdg_toplevel.close. QEMU's HMP mouse commands deliver PS/2 events to the
# guest, which the compositor reads from /dev/input/mouse0.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <boot-image.iso>" >&2
  exit 2
fi

image=$1
serial=$(mktemp)
monitor=$(mktemp)

cleanup() {
  rm -f "$serial" "$monitor"
}
trap cleanup EXIT HUP INT TERM

if ! qemu-system-x86_64 -device help 2>&1 | grep -q "virtio-gpu"; then
  echo "wayland-pointer-check: QEMU has no virtio-gpu device" >&2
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

  for key in w l shift-minus c o m p o s i t o r spc d e m o ret; do
    printf 'sendkey %s\n' "$key"
    sleep 0.1
  done

  wait_for_marker "wl: compositor ready" 30 || true
  wait_for_marker "wl_view: ready" 30 || true
  wait_for_marker "wl_term: ready" 30 || true
  wait_for_marker "wl: focus wl_term" 20 || true

  # The cursor starts at (100,100), inside the wl_view slot. Click to focus,
  # drag by (20,30), release, then close the focused toplevel with Ctrl-W.
  printf 'mouse_move 1 1\n'
  sleep 0.3
  printf 'mouse_button 1\n'
  sleep 0.2
  wait_for_marker "wl: pointer click wl_view" 10 || true
  printf 'mouse_move 20 30\n'
  sleep 0.3
  printf 'mouse_button 0\n'
  sleep 0.3
  wait_for_marker "wl: drag wl_view" 10 || true
  printf 'sendkey ctrl-w\n'
  sleep 0.5
  wait_for_marker "wl: close wl_view" 10 || true

  printf 'quit\n'
} | timeout 150 qemu-system-x86_64 \
  -M q35 -accel tcg -cpu max -smp 1 -m 2G \
  -cdrom "$image" -boot d \
  -device virtio-gpu-pci -vga none \
  -serial "file:$serial" -monitor stdio -display none -no-reboot \
  >"$monitor" 2>&1 || true

status=0
for marker in \
  "wl: pointer click wl_view" \
  "wl: drag wl_view" \
  "wl: close wl_view"; do
  if grep -q "$marker" "$serial"; then
    echo "wayland-pointer-check: $marker"
  else
    echo "wayland-pointer-check: missing marker: $marker" >&2
    status=1
  fi
done

if [ "$status" -ne 0 ]; then
  cat "$serial" >&2
  cat "$monitor" >&2
  exit 1
fi

echo "wayland-pointer-check: passed"
