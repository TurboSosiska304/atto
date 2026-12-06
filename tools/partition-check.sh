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
mbr_image=$(mktemp)
gpt_image=$(mktemp)
log=$(mktemp)

cleanup() {
  rm -f "$mbr_image" "$gpt_image" "$log"
}
trap cleanup EXIT HUP INT TERM

make_mbr_image() {
  python3 - "$1" <<'PY'
import struct
import sys

path = sys.argv[1]
size = 8 * 1024 * 1024
sector = 512
img = bytearray(size)

def put_part(entry, status, ptype, first_lba, count):
    off = 446 + entry * 16
    struct.pack_into('<B', img, off + 0, status)
    # CHS fields are not used by our parser; leave zeros.
    struct.pack_into('<B', img, off + 4, ptype)
    struct.pack_into('<I', img, off + 8, first_lba)
    struct.pack_into('<I', img, off + 12, count)

# Partition 1 starts at LBA 2048, partition 2 after it.
p1_start = 2048
p1_count = 1024
p2_start = p1_start + p1_count
p2_count = 1024
put_part(0, 0x00, 0x83, p1_start, p1_count)
put_part(1, 0x00, 0x83, p2_start, p2_count)
struct.pack_into('<H', img, 510, 0xAA55)

magic = b'ATTO-PART-TEST'
img[p1_start * sector:p1_start * sector + len(magic)] = magic

with open(path, 'wb') as f:
    f.write(img)
PY
}

make_gpt_image() {
  python3 - "$1" <<'PY'
import struct
import sys
import zlib
import uuid

path = sys.argv[1]
size = 8 * 1024 * 1024
sector = 512
img = bytearray(size)

def crc32(data):
    return zlib.crc32(data) & 0xFFFFFFFF

p1_start = 2048
p1_end = p1_start + 1023
p2_start = p1_end + 1
p2_end = p2_start + 1023
first_usable = 34
last_usable = (size // sector) - 34

# Protective MBR
struct.pack_into('<B', img, 446 + 0, 0x00)
struct.pack_into('<B', img, 446 + 4, 0xEE)
struct.pack_into('<I', img, 446 + 8, 1)
struct.pack_into('<I', img, 446 + 12, min((size // sector) - 1, 0xFFFFFFFF))
struct.pack_into('<H', img, 510, 0xAA55)

# GPT entries
entry_size = 128
num_entries = 128
entries = bytearray(entry_size * num_entries)

def write_entry(i, type_guid, uniq_guid, first_lba, last_lba, name):
    off = i * entry_size
    entries[off:off+16] = type_guid.bytes_le
    entries[off+16:off+32] = uniq_guid.bytes_le
    struct.pack_into('<Q', entries, off+32, first_lba)
    struct.pack_into('<Q', entries, off+40, last_lba)
    struct.pack_into('<Q', entries, off+48, 0)
    # name as UTF-16LE
    name_bytes = name.encode('utf-16-le')
    entries[off+56:off+56+len(name_bytes)] = name_bytes[:72]

type_guid = uuid.UUID('0FC63DAF-8483-4772-8E79-3D69D8477DE4')
write_entry(0, type_guid, uuid.uuid4(), p1_start, p1_end, 'part1')
write_entry(1, type_guid, uuid.uuid4(), p2_start, p2_end, 'part2')

entry_array_lba = 2
entry_bytes = bytes(entries)
entry_sectors = (len(entry_bytes) + sector - 1) // sector
img[entry_array_lba * sector:entry_array_lba * sector + len(entry_bytes)] = entry_bytes

# GPT header
header = bytearray(92)
header[0:8] = b'EFI PART'
struct.pack_into('<I', header, 8, 0x00010000)  # revision
struct.pack_into('<I', header, 12, 92)  # header size
struct.pack_into('<I', header, 16, 0)  # crc placeholder
struct.pack_into('<I', header, 20, 0)  # reserved
struct.pack_into('<Q', header, 24, 1)  # current lba
struct.pack_into('<Q', header, 32, (size // sector) - 1)  # backup lba
struct.pack_into('<Q', header, 40, first_usable)
struct.pack_into('<Q', header, 48, last_usable)
header[56:72] = uuid.uuid4().bytes_le
struct.pack_into('<Q', header, 72, entry_array_lba)
struct.pack_into('<I', header, 80, num_entries)
struct.pack_into('<I', header, 84, entry_size)
struct.pack_into('<I', header, 88, crc32(entry_bytes))

struct.pack_into('<I', header, 16, crc32(bytes(header)))
img[1 * sector:1 * sector + len(header)] = header

# Magic in partition 1
magic = b'ATTO-PART-TEST'
img[p1_start * sector:p1_start * sector + len(magic)] = magic

with open(path, 'wb') as f:
    f.write(img)
PY
}

run_case() {
  name=$1
  image=$2
  expect_sda2=$3

  rm -f "$log"
  {
    sleep 2
    printf 'partitiontest\r'
    sleep 5
    printf 'exit\r'
  } | timeout 45 qemu-system-x86_64 \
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
    "atto: block sda1" \
    "partition read ok" \
    "partition write ok" \
    "atto: halting"; do
    if ! grep -q "$marker" "$log"; then
      echo "partition-check: ${name}: missing marker: $marker" >&2
      cat "$log" >&2
      exit 1
    fi
  done

  if [ "$expect_sda2" = "yes" ]; then
    if ! grep -q "atto: block sda2" "$log"; then
      echo "partition-check: ${name}: missing marker: atto: block sda2" >&2
      cat "$log" >&2
      exit 1
    fi
  fi

  if ! dd if="$image" bs=512 skip=2048 count=1 2>/dev/null |
      grep -q "atto part wrote"; then
    echo "partition-check: ${name}: marker was not written to partition 1" >&2
    cat "$log" >&2
    exit 1
  fi
}

make_mbr_image "$mbr_image"
run_case mbr "$mbr_image" yes

make_gpt_image "$gpt_image"
run_case gpt "$gpt_image" yes

echo "partition-check: passed"
