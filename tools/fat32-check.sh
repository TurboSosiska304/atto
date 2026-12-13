#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <atto.iso>" >&2
  exit 2
fi

for tool in qemu-system-x86_64 mkfs.fat fsck.fat mcopy mmd mdir mtype python3 dd; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "fat32-check: missing required tool: $tool" >&2
    exit 2
  fi
done

iso=$1
image=$(mktemp)
log=$(mktemp)
seed_file=$(mktemp)
long_file=$(mktemp)

cleanup() {
  rm -f "$image" "$log" "$seed_file" "$long_file"
}
trap cleanup EXIT HUP INT TERM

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

printf 'seed from host\n' > "$seed_file"
printf 'long filename content\n' > "$long_file"
export MTOOLS_SKIP_CHECK=1
mcopy -i "$image@@$part_offset" "$seed_file" ::/SEED.TXT >/dev/null 2>&1
mmd -i "$image@@$part_offset" ::/LFDIR >/dev/null 2>&1
mcopy -i "$image@@$part_offset" "$long_file" ::/LFDIR/Long\ Name\ File.txt >/dev/null 2>&1

run_qemu() {
  _img=$1
  _out=$2
  {
    sleep 2
    printf 'fat32test\r'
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
    -drive file="$_img",format=raw,if=none,id=disk0 \
    -device ide-hd,drive=disk0,bus=ide.0 >"$_out" 2>&1 || true
}

run_qemu "$image" "$log"

for marker in \
  "atto: fat32 mounted" \
  "fat32 seed ok" \
  "fat32 write ok" \
  "fat32 dir ok" \
  "fat32 unlink ok" \
  "fat32test: all ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "fat32-check: missing marker: $marker" >&2
    tail -n 200 "$log" >&2 || true
    exit 1
  fi
done

if grep -q "PANIC:" "$log"; then
  echo "fat32-check: panic during positive test" >&2
  tail -n 200 "$log" >&2 || true
  exit 1
fi

# Host-side validation.
part_img=$(mktemp)
dd if="$image" of="$part_img" bs=512 skip=2048 count="$part_sectors" >/dev/null 2>&1

fsck_out=$(fsck.fat -n "$part_img" 2>&1) || {
  echo "fat32-check: fsck.fat failed" >&2
  echo "$fsck_out" >&2
  rm -f "$part_img"
  exit 1
}
if echo "$fsck_out" | grep -Eqi "bad|corrupt|error" ; then
  echo "fat32-check: fsck.fat reported issues" >&2
  echo "$fsck_out" >&2
  rm -f "$part_img"
  exit 1
fi

hello=$(mtype -i "$part_img" ::/HELLO.TXT 2>/dev/null || true)
printf '%s' "$hello" | grep -q "hello from fat32" || {
  echo "fat32-check: /HELLO.TXT missing or wrong content" >&2
  echo "got: $hello" >&2
  rm -f "$part_img"
  exit 1
}

long_read=$(mtype -i "$part_img" ::/LFDIR/Long\ Name\ File.txt 2>/dev/null || true)
printf '%s' "$long_read" | grep -q "long filename content" || {
  echo "fat32-check: long name file missing or wrong content" >&2
  echo "got: $long_read" >&2
  rm -f "$part_img"
  exit 1
}

mdir_out=$(mdir -i "$part_img" ::/ 2>/dev/null || true)
echo "$mdir_out" | grep -Eqi "HELLO" || {
  echo "fat32-check: HELLO.TXT not listed" >&2
  echo "$mdir_out" >&2
  rm -f "$part_img"
  exit 1
}
rm -f "$part_img"

echo "fat32-check: positive checks passed"

# Negative checks: corrupted BPB.
bad=$(mktemp)
cp "$image" "$bad"
python3 - "$bad" <<'PY'
import sys
path=sys.argv[1]
off=2048*512
with open(path,'r+b') as f:
    f.seek(off+11)
    f.write(b'\x00\x02') # bytes_per_sector = 512 but also corrupt other field
    f.seek(off+13)
    f.write(b'\x00') # sectors_per_cluster = 0 (invalid)
PY
run_qemu "$bad" "$log"
if grep -q "PANIC:" "$log"; then
  echo "fat32-check: panic on corrupted BPB" >&2
  tail -n 120 "$log" >&2 || true
  rm -f "$bad"
  exit 1
fi
if grep -q "fat32 mounted" "$log"; then
  echo "fat32-check: corrupted BPB was mounted" >&2
  tail -n 120 "$log" >&2 || true
  rm -f "$bad"
  exit 1
fi
rm -f "$bad"
echo "fat32-check: corrupted BPB rejected"

# Negative check: FAT entry points outside volume (corrupt FAT).
bad=$(mktemp)
cp "$image" "$bad"
python3 - "$bad" <<'PY'
import struct, sys
path=sys.argv[1]
# Read BPB to locate FAT
off=2048*512
with open(path,'r+b') as f:
    f.seek(off)
    b=f.read(512)
    reserved=struct.unpack_from('<H',b,14)[0]
    fats=b[16]
    spf=struct.unpack_from('<I',b,36)[0]
    fat_off=off + reserved*512
    # corrupt cluster 2 entry to point way outside
    f.seek(fat_off + 2*4)
    f.write(struct.pack('<I', 0x0FFFFFFF)) # keep root ok
    # corrupt cluster 3 if exists
    f.seek(fat_off + 3*4)
    f.write(struct.pack('<I', 0x0F000000))
PY
run_qemu "$bad" "$log"
if grep -q "PANIC:" "$log"; then
  echo "fat32-check: panic on corrupted FAT" >&2
  tail -n 120 "$log" >&2 || true
  rm -f "$bad"
  exit 1
fi
rm -f "$bad"
echo "fat32-check: corrupted FAT did not panic"

# Negative check: cluster loop in FAT.
bad=$(mktemp)
cp "$image" "$bad"
python3 - "$bad" <<'PY'
import struct, sys
path=sys.argv[1]
off=2048*512
with open(path,'r+b') as f:
    f.seek(off)
    b=f.read(512)
    reserved=struct.unpack_from('<H',b,14)[0]
    fats=b[16]
    spf=struct.unpack_from('<I',b,36)[0]
    fat_off=off + reserved*512
    # create loop: 2 -> 3, 3 -> 2
    f.seek(fat_off + 2*4)
    f.write(struct.pack('<I', 0x00000003))
    f.seek(fat_off + 3*4)
    f.write(struct.pack('<I', 0x00000002))
PY
run_qemu "$bad" "$log"
if grep -q "PANIC:" "$log"; then
  echo "fat32-check: panic on FAT loop" >&2
  tail -n 120 "$log" >&2 || true
  rm -f "$bad"
  exit 1
fi
rm -f "$bad"
echo "fat32-check: FAT loop did not panic"

echo "fat32-check: passed"
