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
    echo "fsck-msdosfs-check: missing required tool: $tool" >&2
    exit 2
  fi
done

iso=$1
clean=$(mktemp)
bad=$(mktemp)
log=$(mktemp)
seed_file=$(mktemp)

cleanup() {
  rm -f "$clean" "$bad" "$log" "$seed_file"
}
trap cleanup EXIT HUP INT TERM

make_fat32_image() {
  img=$1
  dd if=/dev/zero of="$img" bs=1048576 count=64 >/dev/null 2>&1
  mkfs.fat -F 32 -s 1 -S 512 "$img" >/dev/null 2>&1
  printf 'seed from host\n' > "$seed_file"
  export MTOOLS_SKIP_CHECK=1
  mcopy -i "$img" "$seed_file" ::/SEED.TXT >/dev/null 2>&1
  mmd -i "$img" ::/LOST.DIR >/dev/null 2>&1
}

make_fat32_image "$clean"
make_fat32_image "$bad"

# Corrupt the second image by creating a lost cluster chain: mark a free
# cluster as end-of-chain without any directory entry referencing it.
python3 - "$bad" <<'PY'
import struct
import sys

path = sys.argv[1]
with open(path, 'r+b') as f:
    bpb = f.read(512)
    if bpb[510] != 0x55 or bpb[511] != 0xAA:
        raise SystemExit('bad boot signature')
    bytes_per_sec = struct.unpack_from('<H', bpb, 11)[0]
    sec_per_clus = bpb[13]
    reserved = struct.unpack_from('<H', bpb, 14)[0]
    fats = bpb[16]
    fat_secs = struct.unpack_from('<I', bpb, 36)[0]
    if fat_secs == 0:
        fat_secs = struct.unpack_from('<H', bpb, 22)[0]
    fat_off = reserved * bytes_per_sec
    total = struct.unpack_from('<I', bpb, 32)[0]
    if total == 0:
        total = struct.unpack_from('<H', bpb, 19)[0]
    root_ents = struct.unpack_from('<H', bpb, 17)[0]
    first_data = (reserved + fats * fat_secs +
                  ((root_ents * 32) + bytes_per_sec - 1) // bytes_per_sec)
    data_secs = total - first_data
    clusters = data_secs // sec_per_clus
    # Find a free cluster and mark it as EOF (lost cluster).
    found = None
    for cl in range(2, clusters + 2):
        f.seek(fat_off + cl * 4)
        val = struct.unpack('<I', f.read(4))[0] & 0x0FFFFFFF
        if val == 0:
            found = cl
            break
    if found is None:
        raise SystemExit('no free cluster found')
    f.seek(fat_off + found * 4)
    f.write(struct.pack('<I', 0x0FFFFFF8))
    # Mirror to second FAT if present.
    if fats > 1:
        f.seek(fat_off + fat_secs * bytes_per_sec + found * 4)
        f.write(struct.pack('<I', 0x0FFFFFF8))
    print('corrupted cluster', found)
PY

{
  sleep 2
  printf 'fsck_msdosfs_test\r'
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
  -drive file="$clean",format=raw,if=none,id=disk0 \
  -device ide-hd,drive=disk0,bus=ide.0 \
  -drive file="$bad",format=raw,if=none,id=disk1 \
  -device ide-hd,drive=disk1,bus=ide.1 >"$log" 2>&1 || true

for marker in \
  "fsck-msdosfs: start" \
  "fsck-msdosfs: clean-exit:0" \
  "fsck-msdosfs: clean ok" \
  "fsck-msdosfs: corrupt detected" \
  "fsck-msdosfs: repair-exit:0" \
  "fsck-msdosfs: repair ok" \
  "fsck-msdosfs: repaired-exit:0" \
  "fsck-msdosfs: repaired clean" \
  "fsck-msdosfs: all ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "fsck-msdosfs-check: missing marker: $marker" >&2
    tail -n 220 "$log" >&2 || true
    exit 1
  fi
done

# The corrupted case must not report success as clean.
if grep -q "fsck-msdosfs: bad-exit:0" "$log"; then
  echo "fsck-msdosfs-check: corrupted image was reported clean" >&2
  tail -n 120 "$log" >&2 || true
  exit 1
fi

if grep -q "PANIC:" "$log"; then
  echo "fsck-msdosfs-check: panic" >&2
  tail -n 220 "$log" >&2 || true
  exit 1
fi

# Host-side verification of the repaired image.
fsck_out=$(fsck.fat -n "$bad" 2>&1) || {
  echo "fsck-msdosfs-check: host fsck.fat failed after repair" >&2
  echo "$fsck_out" >&2
  exit 1
}
if echo "$fsck_out" | grep -Eqi "bad|corrupt|error|left cluster|chains" ; then
  echo "fsck-msdosfs-check: host fsck.fat reported issues after repair" >&2
  echo "$fsck_out" >&2
  exit 1
fi

seed_read=$(mtype -i "$bad" ::/SEED.TXT 2>/dev/null || true)
printf '%s' "$seed_read" | grep -q "seed from host" || {
  echo "fsck-msdosfs-check: SEED.TXT missing or wrong after repair" >&2
  echo "got: $seed_read" >&2
  exit 1
}

echo "fsck-msdosfs-check: passed"
