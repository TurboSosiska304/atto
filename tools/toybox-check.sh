#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <atto.iso>" >&2
  exit 2
fi

for tool in qemu-system-x86_64 mke2fs e2fsck debugfs python3 dd; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "toybox-check: missing required tool: $tool" >&2
    exit 2
  fi
done

iso=$1
image=$(mktemp)
part=$(mktemp)
log=$(mktemp)

cleanup() {
  rm -f "$image" "$part" "$log"
}
trap cleanup EXIT HUP INT TERM

# 32 MiB disk with MBR partition 1 starting at LBA 2048.
dd if=/dev/zero of="$image" bs=1048576 count=32 >/dev/null 2>&1
python3 - "$image" <<'PY'
import struct
import sys

path = sys.argv[1]
sector = 512
size = 32 * 1024 * 1024
with open(path, 'r+b') as f:
    img = bytearray(f.read())
    start = 2048
    count = (size // sector) - start
    off = 446
    struct.pack_into('<B', img, off + 0, 0x00)
    struct.pack_into('<B', img, off + 4, 0x83)
    struct.pack_into('<I', img, off + 8, start)
    struct.pack_into('<I', img, off + 12, count)
    struct.pack_into('<H', img, 510, 0xAA55)
    f.seek(0)
    f.write(img)
PY

dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1
mke2fs -q -F -b 1024 -I 128 -t ext2 "$part" >/dev/null 2>&1
dd if="$part" of="$image" bs=512 seek=2048 conv=notrunc >/dev/null 2>&1

{
  sleep 2
  printf '/bin/dash /bin/toyboxtest\r'
  sleep 12
  printf 'exit\r'
} | timeout 120 qemu-system-x86_64 \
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
  -drive file="$image",format=raw,if=none,id=disk0 \
  -device ide-hd,drive=disk0,bus=ide.0 >"$log" 2>&1 || true

for marker in \
  "atto: ext2 mounted sda1 at /mnt" \
  "toybox: start" \
  "toybox: echo ok" \
  "toybox: truefalse ok" \
  "toybox: mkdir ok" \
  "toybox: cat ok" \
  "toybox: wc ok" \
  "toybox: head ok" \
  "toybox: tail ok" \
  "toybox: ls ok" \
  "toybox: rm ok" \
  "toybox: sleep ok" \
  "toybox: sh ok" \
  "toybox: ext2 ok" \
  "toybox: all ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "toybox-check: missing marker: $marker" >&2
    tail -n 200 "$log" >&2 || true
    exit 1
  fi
done

for marker in "toybox: cp" "toybox: mv"; do
  if ! grep -q "$marker" "$log"; then
    echo "toybox-check: missing marker: $marker" >&2
    tail -n 200 "$log" >&2 || true
    exit 1
  fi
done

if grep -q "KERNEL PANIC" "$log"; then
  echo "toybox-check: panic detected" >&2
  tail -n 200 "$log" >&2 || true
  exit 1
fi

dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1
e2fsck_out=$(e2fsck -fn "$part" 2>&1)
e2fsck_rc=$?
if [ "$e2fsck_rc" -ne 0 ]; then
  echo "toybox-check: e2fsck failed (exit $e2fsck_rc)" >&2
  echo "$e2fsck_out" >&2
  exit 1
fi

content=$(debugfs -R "cat /tbdir/persist.txt" "$part" 2>/dev/null || true)
printf '%s' "$content" | grep -q "persist" || {
  echo "toybox-check: /tbdir/persist.txt missing or wrong content" >&2
  echo "got: $content" >&2
  exit 1
}

echo "toybox-check: passed"
