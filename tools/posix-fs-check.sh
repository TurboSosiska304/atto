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
    echo "posix-fs-check: missing required tool: $tool" >&2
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
      echo "posix-fs-check: missing marker: $marker" >&2
      tail -n 200 "$log" >&2 || true
      exit 1
    fi
  done
}

echo "posix-fs-check: ext2"
make_disk
dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1
mke2fs -q -F -b 1024 -I 128 -t ext2 "$part" >/dev/null 2>&1
dd if="$part" of="$image" bs=512 seek=2048 conv=notrunc >/dev/null 2>&1

run_qemu "posixfs"
check_markers \
  "atto: ext2 mounted sda1 at /mnt" \
  "posixfs rename same-dir ok" \
  "posixfs rename cross-dir ok" \
  "posixfs rename replace ok" \
  "posixfs truncate shrink ok" \
  "posixfs truncate grow ok" \
  "posixfs ftruncate ok" \
  "posixfs cross-device exdev ok" \
  "posixfs non-empty dir ok" \
  "posixfs truncate dir eisdir ok" \
  "posixfs dir-over-file ok" \
  "posixfs: all ok" \
  "atto: halting"

dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1
e2fsck_out=$(e2fsck -fn "$part" 2>&1)
e2fsck_rc=$?
if [ "$e2fsck_rc" -ne 0 ]; then
  echo "posix-fs-check: ext2 e2fsck failed (exit $e2fsck_rc)" >&2
  echo "$e2fsck_out" >&2
  exit 1
fi
content=$(debugfs -R "cat /pfs/b/tgt.txt" "$part" 2>/dev/null || true)
printf '%s' "$content" | grep -q "new" || {
  echo "posix-fs-check: ext2 renamed/replaced content missing" >&2
  exit 1
}
trunc_content=$(debugfs -R "cat /pfs/trunc.txt" "$part" 2>/dev/null | od -An -tx1 | tr -s ' \n' ' ' | sed 's/^ //; s/ $//')
echo "$trunc_content" | grep -q "30 31 32 33 00 00 00 00 00 00 00 00" || {
  echo "posix-fs-check: ext2 truncated content wrong" >&2
  echo "got: $trunc_content" >&2
  exit 1
}
echo "posix-fs-check: ext2 ok"

echo "posix-fs-check: fat32"
make_disk
# partition type 0x0C for FAT32 LBA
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
    struct.pack_into('<B', img, off + 4, 0x0C)
    struct.pack_into('<I', img, off + 8, start)
    struct.pack_into('<I', img, off + 12, count)
    struct.pack_into('<H', img, 510, 0xAA55)
    f.seek(0)
    f.write(img)
PY
if command -v mkfs.fat >/dev/null 2>&1; then
  mkfs.fat -F 32 -s 1 -S 512 --offset 2048 "$image" >/dev/null 2>&1
elif command -v newfs_msdos >/dev/null 2>&1; then
  dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1
  newfs_msdos -F 32 -S 512 -c 1 -@ 0 -b 2048 "$part" >/dev/null 2>&1
  dd if="$part" of="$image" bs=512 seek=2048 conv=notrunc >/dev/null 2>&1
else
  echo "posix-fs-check: missing mkfs.fat/newfs_msdos" >&2
  exit 2
fi

run_qemu "posixfs"
check_markers \
  "atto: fat32 mounted sda1 at /mnt" \
  "posixfs rename same-dir ok" \
  "posixfs rename cross-dir ok" \
  "posixfs rename replace ok" \
  "posixfs truncate shrink ok" \
  "posixfs truncate grow ok" \
  "posixfs ftruncate ok" \
  "posixfs cross-device exdev ok" \
  "posixfs non-empty dir ok" \
  "posixfs truncate dir eisdir ok" \
  "posixfs dir-over-file ok" \
  "posixfs: all ok" \
  "atto: halting"

dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1
if command -v fsck.fat >/dev/null 2>&1; then
  fsck_out=$(fsck.fat -n "$part" 2>&1)
  fsck_rc=$?
  if [ "$fsck_rc" -ne 0 ]; then
    echo "posix-fs-check: fsck.fat failed (exit $fsck_rc)" >&2
    echo "$fsck_out" >&2
    exit 1
  fi
  if echo "$fsck_out" | grep -Eqi "bad|corrupt|error|fix"; then
    echo "posix-fs-check: fsck.fat reported issues" >&2
    echo "$fsck_out" >&2
    exit 1
  fi
fi

if command -v mdir >/dev/null 2>&1; then
  mdir -i "$image@@$((2048*512))" ::/PFS/B/ >/dev/null 2>&1 || true
fi
if command -v mtype >/dev/null 2>&1; then
  fat_content=$(mtype -i "$image@@$((2048*512))" ::/PFS/B/TGT.TXT 2>/dev/null || true)
  printf '%s' "$fat_content" | grep -q "new" || {
    echo "posix-fs-check: fat32 renamed/replaced content missing" >&2
    exit 1
  }
  trunc_content=$(mtype -i "$image@@$((2048*512))" ::/PFS/TRUNC.TXT 2>/dev/null | od -An -tx1 | tr -s ' \n' ' ' | sed 's/^ //; s/ $//')
  echo "$trunc_content" | grep -q "30 31 32 33 00 00 00 00 00 00 00 00" || {
    echo "posix-fs-check: fat32 truncated content wrong" >&2
    echo "got: $trunc_content" >&2
    exit 1
  }
fi

echo "posix-fs-check: fat32 ok"
echo "posix-fs-check: passed"
