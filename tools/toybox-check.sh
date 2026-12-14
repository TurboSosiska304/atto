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

fail=0
status_line() {
  name=$1
  marker=$2
  if grep -q "$marker" "$log"; then
    printf 'toybox-check: %-10s PASS\n' "$name"
  else
    printf 'toybox-check: %-10s FAIL (missing: %s)\n' "$name" "$marker" >&2
    fail=1
  fi
}

status_line echo      "toybox: echo ok"
status_line truefalse "toybox: truefalse ok"
status_line mkdir     "toybox: mkdir ok"
status_line cat       "toybox: cat ok"
status_line wc        "toybox: wc ok"
status_line head      "toybox: head ok"
status_line tail      "toybox: tail ok"
status_line ls        "toybox: ls ok"
status_line rm        "toybox: rm ok"
status_line sleep     "toybox: sleep ok"
status_line sh        "toybox: sh ok"
status_line ext2      "toybox: ext2 ok"

# cp/mv are required; the test emits "ok" or an explicit "skip (...)" marker.
if grep -q "toybox: cp ok" "$log"; then
  printf 'toybox-check: %-10s PASS\n' "cp"
elif grep -q "toybox: cp skip" "$log"; then
  printf 'toybox-check: %-10s FAIL (skip marker present)\n' "cp" >&2
  fail=1
else
  printf 'toybox-check: %-10s FAIL (missing marker)\n' "cp" >&2
  fail=1
fi
if grep -q "toybox: mv ok" "$log"; then
  printf 'toybox-check: %-10s PASS\n' "mv"
elif grep -q "toybox: mv skip" "$log"; then
  printf 'toybox-check: %-10s FAIL (skip marker present)\n' "mv" >&2
  fail=1
else
  printf 'toybox-check: %-10s FAIL (missing marker)\n' "mv" >&2
  fail=1
fi

for marker in \
  "atto: ext2 mounted sda1 at /mnt" \
  "toybox: start" \
  "toybox: all ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    printf 'toybox-check: %-10s FAIL (missing: %s)\n' "boot" "$marker" >&2
    fail=1
  fi
done

if grep -q "KERNEL PANIC" "$log"; then
  echo "toybox-check: panic detected" >&2
  tail -n 200 "$log" >&2 || true
  fail=1
fi

dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1
e2fsck_out=$(e2fsck -fn "$part" 2>&1)
e2fsck_rc=$?
if [ "$e2fsck_rc" -ne 0 ]; then
  echo "toybox-check: e2fsck failed (exit $e2fsck_rc)" >&2
  echo "$e2fsck_out" >&2
  fail=1
else
  printf 'toybox-check: %-10s PASS\n' "e2fsck"
fi

content=$(debugfs -R "cat /tbdir/persist.txt" "$part" 2>/dev/null || true)
if printf '%s' "$content" | grep -q "persist"; then
  printf 'toybox-check: %-10s PASS\n' "persist"
else
  printf 'toybox-check: %-10s FAIL (persist.txt missing/wrong)\n' "persist" >&2
  echo "got: $content" >&2
  fail=1
fi

if [ "$fail" -ne 0 ]; then
  echo "toybox-check: FAILED" >&2
  tail -n 200 "$log" >&2 || true
  exit 1
fi

echo "toybox-check: passed"
