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
    echo "ext3-check: missing required tool: $tool" >&2
    exit 2
  fi
done

iso=$1
image=$(mktemp)
part=$(mktemp)
log=$(mktemp)

cleanup() { rm -f "$image" "$part" "$log" "${part}.seed"; }
trap cleanup EXIT HUP INT TERM

dd if=/dev/zero of="$image" bs=1048576 count=32 >/dev/null 2>&1
python3 - "$image" <<'PY'
import struct, sys
path=sys.argv[1]
sector=512; size=32*1024*1024
img=bytearray(open(path,'rb').read())
start=2048; count=(size//sector)-start
off=446
struct.pack_into('<B',img,off+0,0x00)
struct.pack_into('<B',img,off+4,0x83)
struct.pack_into('<I',img,off+8,start)
struct.pack_into('<I',img,off+12,count)
struct.pack_into('<H',img,510,0xAA55)
open(path,'wb').write(img)
PY

dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1
mke2fs -q -F -b 1024 -I 128 -t ext3 -O has_journal,filetype,sparse_super,large_file,ext_attr,^resize_inode,^metadata_csum,^64bit,^dir_index,^orphan_file,^huge_file,^dir_nlink,^extra_isize,^flex_bg,^quota,^project,^metadata_csum_seed >/dev/null 2>&1
printf 'seed from host\n' > "${part}.seed"
debugfs -w -R "write ${part}.seed seed.txt" "$part" >/dev/null 2>&1
dd if="$part" of="$image" bs=512 seek=2048 conv=notrunc >/dev/null 2>&1

{
  sleep 8
  printf 'ext2test\r'
  sleep 8
  printf 'exit\r'
} | timeout 60 qemu-system-x86_64 \
  -M q35 -accel tcg -cpu max -m 2G \
  -cdrom "$iso" -boot d -serial stdio -monitor none -display none -no-reboot \
  -drive file="$image",format=raw,if=none,id=disk0 \
  -device ide-hd,drive=disk0,bus=ide.0 >"$log" 2>&1 || true

for marker in \
  "atto: ext3 mounted sda1 at /mnt" \
  "ext2test: all ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "ext3-check: missing marker: $marker" >&2
    tail -n 200 "$log" >&2 || true
    exit 1
  fi
done

dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1
e2fsck_out=$(e2fsck -fn "$part" 2>&1) || { echo "ext3-check: e2fsck failed" >&2; echo "$e2fsck_out" >&2; exit 1; }
echo "$e2fsck_out" | grep -Eq "errors|corrupt|BAD" && { echo "ext3-check: e2fsck reported errors" >&2; echo "$e2fsck_out" >&2; exit 1; }

echo "ext3-check: passed"
