#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <atto.iso>" >&2
  exit 2
fi

for tool in qemu-system-x86_64 mkfs.fat fsck.fat mcopy python3 dd; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "fat32-writeback-check: missing required tool: $tool" >&2
    exit 2
  fi
done

iso=$1
image=$(mktemp)
log=$(mktemp)
part_img=$(mktemp)
trap 'rm -f "$image" "$log" "$part_img" "$part_img.wb" "$part_img.wb2"' EXIT HUP INT TERM

# 64 MiB disk with MBR partition 1 starting at LBA 2048, type 0x0C.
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
    struct.pack_into('<B', img, off + 4, 0x0C)
    struct.pack_into('<I', img, off + 8, start)
    struct.pack_into('<I', img, off + 12, count)
    struct.pack_into('<H', img, 510, 0xAA55)
    f.seek(0)
    f.write(img)
PY

part_offset=$((2048 * 512))
part_sectors=$(( (64 * 1024 * 1024 / 512) - 2048 ))
mkfs.fat -F 32 -s 1 -S 512 --offset 2048 "$image" >/dev/null 2>&1

export MTOOLS_SKIP_CHECK=1
printf 'atto page cache 0123456789abcdef' > "$part_img"
python3 - "$part_img" <<'PY'
import sys
path = sys.argv[1]
data = (b"atto page cache 0123456789abcdef" * 1024)[:16384]
open(path, 'wb').write(data)
PY
mcopy -i "$image@@$part_offset" "$part_img" ::/CACHE.BIN >/dev/null 2>&1

{
  sleep 3
  printf 'cachetest\r'
  sleep 12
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

for marker in \
  "atto: fat32 mounted" \
  "cache readahead ok" \
  "cache read ok" \
  "cache reread ok" \
  "cache stats ok" \
  "cache write ok" \
  "cache writeback ok" \
  "cache overwrite ok" \
  "cachetest: all ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "fat32-writeback-check: missing marker: $marker" >&2
    tail -n 160 "$log" >&2 || true
    exit 1
  fi
done

if grep -q "PANIC:" "$log"; then
  echo "fat32-writeback-check: panic during test" >&2
  tail -n 160 "$log" >&2 || true
  exit 1
fi

dd if="$image" of="$part_img" bs=512 skip=2048 count="$part_sectors" >/dev/null 2>&1
fsck.fat -n "$part_img" >/dev/null

mcopy -i "$image@@$part_offset" ::/WB.BIN "$part_img.wb" >/dev/null 2>&1
python3 - "$part_img.wb" <<'PY'
import sys
data = open(sys.argv[1], 'rb').read()
want = bytes(((i * 7 + 13) & 0xFF) for i in range(5000))
if len(data) != len(want):
    raise SystemExit('fat32-writeback-check: wb.bin size mismatch on disk: %d' % len(data))
if data != want:
    raise SystemExit('fat32-writeback-check: wb.bin content mismatch on disk')
PY

mcopy -i "$image@@$part_offset" ::/WB2.BIN "$part_img.wb2" >/dev/null 2>&1
python3 - "$part_img.wb2" <<'PY'
import sys
data = open(sys.argv[1], 'rb').read()
want = bytearray(i & 0xFF for i in range(4096))
for i in range(128):
    want[2048 + i] = (0xAA ^ i) & 0xFF
want.extend((0x55 ^ i) & 0xFF for i in range(512))
want = bytes(want)
if len(data) != len(want):
    raise SystemExit('fat32-writeback-check: wb2.bin size mismatch on disk: %d' % len(data))
if data != want:
    for i,(a,b) in enumerate(zip(data,want)):
        if a!=b:
            raise SystemExit('fat32-writeback-check: wb2.bin mismatch at %d got=%d want=%d' % (i,a,b))
    raise SystemExit('fat32-writeback-check: wb2.bin content mismatch on disk')
PY

echo "fat32-writeback-check: passed"
