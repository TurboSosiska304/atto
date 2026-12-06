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
image=$(mktemp)
log=$(mktemp)

cleanup() {
  rm -f "$image" "$log"
}
trap cleanup EXIT HUP INT TERM

# Eight MiB is enough for the test and keeps the image small.
dd if=/dev/zero of="$image" bs=1048576 count=8 2>/dev/null
printf 'ATTO-DISK-TEST' | dd of="$image" bs=1 conv=notrunc 2>/dev/null

{
  sleep 2
  printf 'usbtest\r'
  sleep 8
  printf 'exit\r'
} | timeout 60 qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -m 2G \
  -cdrom "$iso" \
  -boot d \
  -serial stdio \
  -monitor none \
  -display none \
  -no-reboot \
  -device qemu-xhci,id=xhci \
  -drive file="$image",format=raw,if=none,id=usbdisk \
  -device usb-storage,drive=usbdisk,bus=xhci.0 >"$log" 2>&1 || true

for marker in \
  "atto: block usb0" \
  "disk read ok" \
  "disk write ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "usb-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

if ! dd if="$image" bs=512 skip=1 count=1 2>/dev/null |
    grep -q "atto wrote this"; then
  echo "usb-check: marker was not written to the image" >&2
  cat "$log" >&2
  exit 1
fi

echo "usb-check: passed"
