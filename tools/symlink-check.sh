#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <atto.iso>" >&2
  exit 2
fi

for tool in qemu-system-x86_64 mke2fs e2fsck debugfs mkfs.fat python3 dd; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "symlink-check: missing required tool: $tool" >&2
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

make_disk() {
  dd if=/dev/zero of="$image" bs=1048576 count=64 >/dev/null 2>&1
  python3 - "$image" <<'PY'
import struct
import sys

path = sys.argv[1]
sector = 512
size = 64 * 1024 * 1024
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
}

run_qemu() {
  cmd="$1"
  {
    sleep 2
    printf '%s\r' "$cmd"
    sleep 8
    printf 'exit\r'
  } | timeout 90 qemu-system-x86_64 \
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
}

check_markers() {
  for marker in "$@"; do
    if ! grep -q "$marker" "$log"; then
      echo "symlink-check: missing marker: $marker" >&2
      tail -n 200 "$log" >&2 || true
      exit 1
    fi
  done
}

echo "symlink-check: ramfs"
make_disk
run_qemu "symlinktest /tmp"
check_markers \
  "symlinktest basic ok" \
  "symlinktest relative ok" \
  "symlinktest dangling ok" \
  "symlinktest nofollow ok" \
  "symlinktest eloop ok" \
  "symlinktest rename/unlink ok" \
  "symlinktest dirlink ok" \
  "symlinktest getdents ok" \
  "symlinktest: all tests passed" \
  "atto: halting"

echo "symlink-check: ext2"
make_disk
dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1
mke2fs -q -F -b 1024 -I 128 -t ext2 "$part" >/dev/null 2>&1
dd if="$part" of="$image" bs=512 seek=2048 conv=notrunc >/dev/null 2>&1

run_qemu "symlinktest /mnt"
check_markers \
  "atto: ext2 mounted sda1 at /mnt" \
  "symlinktest basic ok" \
  "symlinktest relative ok" \
  "symlinktest dangling ok" \
  "symlinktest nofollow ok" \
  "symlinktest eloop ok" \
  "symlinktest rename/unlink ok" \
  "symlinktest dirlink ok" \
  "symlinktest getdents ok" \
  "symlinktest: all tests passed" \
  "atto: halting"

dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1
e2fsck_out=$(e2fsck -fn "$part" 2>&1)
e2fsck_rc=$?
if [ "$e2fsck_rc" -ne 0 ]; then
  echo "symlink-check: ext2 e2fsck failed (exit $e2fsck_rc)" >&2
  echo "$e2fsck_out" >&2
  exit 1
fi

stat_out=$(debugfs -R "stat /slt/rel.txt" "$part" 2>/dev/null || true)
printf '%s\n' "$stat_out" | grep -q "Type: symlink" || {
  echo "symlink-check: ext2 debugfs type is not symlink" >&2
  printf '%s\n' "$stat_out" >&2
  exit 1
}
printf '%s\n' "$stat_out" | grep -Eq "Fast link dest: \"target.txt\"|target.txt" || {
  echo "symlink-check: ext2 debugfs symlink target missing" >&2
  printf '%s\n' "$stat_out" >&2
  exit 1
}

echo "symlink-check: fat32 EOPNOTSUPP"
make_disk
dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1
mkfs.fat -F 32 -n ATTOFAT "$part" >/dev/null 2>&1
dd if="$part" of="$image" bs=512 seek=2048 conv=notrunc >/dev/null 2>&1

run_qemu "symlinktest /mnt nosymlink"
check_markers \
  "symlinktest fat32 nosymlink ok" \
  "atto: halting"

echo "symlink-check: ok"
