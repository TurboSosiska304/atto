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
    echo "ext4-check: missing required tool: $tool" >&2
    exit 2
  fi
done

iso=$1
work=$(mktemp -d "${TMPDIR:-/tmp}/atto-ext4-check.XXXXXX")
image="$work/disk.img"
part="$work/part.img"
log="$work/serial.log"
fifo="$work/stdin"
qemu_pid=""

cleanup() {
  if [ -n "$qemu_pid" ]; then
    kill "$qemu_pid" 2>/dev/null || true
    wait "$qemu_pid" 2>/dev/null || true
  fi
  rm -rf "$work"
}
trap cleanup EXIT HUP INT TERM

wait_for_log() {
  marker="$1"
  limit="$2"
  waited=0
  while [ "$waited" -lt "$limit" ]; do
    if grep -q "$marker" "$log" 2>/dev/null; then
      return 0
    fi
    if [ -n "$qemu_pid" ] && ! kill -0 "$qemu_pid" 2>/dev/null; then
      return 1
    fi
    sleep 1
    waited=$((waited + 1))
  done
  return 1
}

prompt_count() {
  grep -o 'atto# ' "$log" 2>/dev/null | wc -l | tr -d ' '
}

wait_for_prompts() {
  want="$1"
  limit="$2"
  waited=0
  while [ "$waited" -lt "$limit" ]; do
    if [ "$(prompt_count)" -ge "$want" ]; then
      return 0
    fi
    if [ -n "$qemu_pid" ] && ! kill -0 "$qemu_pid" 2>/dev/null; then
      return 1
    fi
    sleep 1
    waited=$((waited + 1))
  done
  return 1
}

send_chars() {
  rest="$1"
  while [ -n "$rest" ]; do
    ch=${rest%"${rest#?}"}
    printf '%s' "$ch" >&3
    sleep 0.01
    rest=${rest#?}
  done
}

fail_qemu() {
  echo "ext4-check: $1" >&2
  tail -n 160 "$log" >&2 || true
  exec 3>&- 2>/dev/null || true
  if [ -n "$qemu_pid" ]; then
    kill "$qemu_pid" 2>/dev/null || true
    wait "$qemu_pid" 2>/dev/null || true
    qemu_pid=""
  fi
  exit 1
}

run_qemu_cmd() {
  cmd="$1"
  timeout_s="$2"
  rm -f "$fifo"
  mkfifo "$fifo"
  : > "$log"
  timeout "$timeout_s" qemu-system-x86_64 \
    -M q35 -accel tcg -cpu max -m 2G \
    -cdrom "$iso" -boot d -serial stdio -monitor none -display none -no-reboot \
    -drive file="$image",format=raw,if=none,id=disk0 \
    -device ide-hd,drive=disk0,bus=ide.0 <"$fifo" >"$log" 2>&1 &
  qemu_pid=$!
  exec 3<>"$fifo"
  if ! wait_for_prompts 1 90; then
    fail_qemu "guest shell did not become ready"
  fi
  cr=$(printf '\r')
  send_chars "$cmd$cr"
  if ! wait_for_prompts 2 90; then
    fail_qemu "command did not return to shell prompt: $cmd"
  fi
  send_chars "exit$cr"
  wait_for_log "atto: halting" 15 || true
  exec 3>&-
  kill "$qemu_pid" 2>/dev/null || true
  wait "$qemu_pid" 2>/dev/null || true
  qemu_pid=""
}

assert_marker() {
  marker="$1"
  if ! grep -q "$marker" "$log"; then
    echo "ext4-check: missing marker: $marker" >&2
    tail -n 200 "$log" >&2 || true
    exit 1
  fi
}

assert_marker_any() {
  if ! grep -q "$1" "$log" && ! grep -q "$2" "$log"; then
    echo "ext4-check: missing marker: $1 or $2" >&2
    tail -n 200 "$log" >&2 || true
    exit 1
  fi
}

assert_no_marker() {
  marker="$1"
  if grep -q "$marker" "$log"; then
    echo "ext4-check: unexpected marker: $marker" >&2
    tail -n 200 "$log" >&2 || true
    exit 1
  fi
}

check_e2fsck() {
  label="$1"
  if ! e2fsck_out=$(e2fsck -fn "$part" 2>&1); then
    echo "ext4-check: e2fsck failed ($label)" >&2
    echo "$e2fsck_out" >&2
    exit 1
  fi
  if printf '%s\n' "$e2fsck_out" | grep -Eq "errors|corrupt|BAD"; then
    echo "ext4-check: e2fsck reported errors ($label)" >&2
    echo "$e2fsck_out" >&2
    exit 1
  fi
}

check_content() {
  label="$1"
  content=$(debugfs -R "cat /hello.txt" "$part" 2>/dev/null || true)
  if ! printf '%s' "$content" | grep -q "hello from ext4"; then
    echo "ext4-check: /hello.txt missing or wrong ($label)" >&2
    printf 'got: %s\n' "$content" >&2
    exit 1
  fi
}

make_disk() {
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
}

extract_part() {
  dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1
}

write_part() {
  dd if="$part" of="$image" bs=512 seek=2048 conv=notrunc >/dev/null 2>&1
}

# Case 1: clean ext4 (supported features, no dir_index/metadata_csum/64bit)
make_disk
extract_part
mke2fs -q -F -b 1024 -I 256 -t ext4 \
  -O extent,filetype,sparse_super,large_file,extra_isize,has_journal,ext_attr,resize_inode,^metadata_csum,^64bit,^dir_index,^huge_file,^dir_nlink,^orphan_file,^flex_bg,^casefold,^encrypt,^verity,^ea_inode,^inline_data \
  "$part" >/dev/null 2>&1
printf 'seed from host\n' > "$work/seed"
debugfs -w -R "write $work/seed seed.txt" "$part" >/dev/null 2>&1
write_part
run_qemu_cmd "ext4test" 120
assert_marker "atto: ext4 mounted sda1 at /mnt"
assert_marker "ext4test: ok"
assert_marker "atto: halting"
extract_part
check_e2fsck "1k extents"
check_content "1k extents"

# Case 2: ext4 with 64bit/flex_bg/extent (supported subset)
make_disk
extract_part
mke2fs -q -F -b 4096 -I 256 -t ext4 \
  -O extent,filetype,sparse_super,large_file,extra_isize,has_journal,ext_attr,resize_inode,64bit,flex_bg,^metadata_csum,^dir_index,^huge_file,^dir_nlink,^orphan_file,^casefold,^encrypt,^verity,^ea_inode,^inline_data \
  "$part" >/dev/null 2>&1
printf 'seed from host\n' > "$work/seed"
debugfs -w -R "write $work/seed seed.txt" "$part" >/dev/null 2>&1
write_part
run_qemu_cmd "ext4test" 120
assert_marker "atto: ext4 mounted sda1 at /mnt"
assert_marker "ext4test: ok"
assert_marker "atto: halting"
extract_part
check_e2fsck "64bit flex_bg"
check_content "64bit flex_bg"

# Case 3: ext4 metadata_csum refused cleanly (other unsupported flags off)
make_disk
extract_part
mke2fs -q -F -b 4096 -I 256 -t ext4 \
  -O extent,filetype,sparse_super,large_file,extra_isize,has_journal,ext_attr,resize_inode,64bit,flex_bg,metadata_csum,^metadata_csum_seed,^dir_index,^huge_file,^dir_nlink,^orphan_file,^casefold,^encrypt,^verity,^ea_inode,^inline_data \
  "$part" >/dev/null 2>&1
write_part
run_qemu_cmd "echo noext4" 120
assert_no_marker "atto: ext4 mounted sda1 at /mnt"
assert_marker "ext4: unsupported ro_compat METADATA_CSUM"

# Case 4: dirty journal / RECOVER refused before any write
make_disk
extract_part
mke2fs -q -F -b 1024 -I 256 -t ext4 \
  -O extent,filetype,sparse_super,large_file,extra_isize,has_journal,ext_attr,resize_inode,^metadata_csum,^64bit,^dir_index,^huge_file,^dir_nlink,^orphan_file,^flex_bg \
  "$part" >/dev/null 2>&1
python3 - "$part" <<'PY'
import struct
import sys

p = sys.argv[1]
data = bytearray(open(p, 'rb').read())
sb = data[1024:2048]
if struct.unpack_from('<H', sb, 56)[0] != 0xEF53:
    raise SystemExit('bad sb')
block_size = 1024 << struct.unpack_from('<I', sb, 24)[0]
journal_inum = struct.unpack_from('<I', sb, 224)[0]
inode_size = struct.unpack_from('<H', sb, 88)[0] or 128
gd_off = block_size * (2 if block_size == 1024 else 1)
inode_table = struct.unpack_from('<I', data, gd_off + 8)[0]
ino_off = inode_table * block_size + (journal_inum - 1) * inode_size
i_block = data[ino_off + 40:ino_off + 100]
if struct.unpack_from('<H', i_block, 0)[0] == 0xF30A:
    start_hi = struct.unpack_from('<H', i_block, 12 + 6)[0]
    start_lo = struct.unpack_from('<I', i_block, 12 + 8)[0]
    j0 = ((start_hi << 32) | start_lo) * block_size
else:
    j0 = struct.unpack_from('<I', i_block, 0)[0] * block_size
# Journal superblock: sequence at +24, s_start at +28 (big endian).
data[j0 + 24:j0 + 28] = struct.pack('>I', 2)
data[j0 + 28:j0 + 32] = struct.pack('>I', 1)
open(p, 'wb').write(data)
PY
write_part
run_qemu_cmd "echo dirty" 120
assert_no_marker "atto: ext4 mounted sda1 at /mnt"
assert_marker "ext4: mount refused: journal needs recovery"

# Case 5: dir_index refused
make_disk
extract_part
mke2fs -q -F -b 1024 -I 256 -t ext4 \
  -O extent,filetype,sparse_super,large_file,extra_isize,has_journal,ext_attr,resize_inode,dir_index,^metadata_csum,^64bit,^huge_file,^dir_nlink,^orphan_file,^flex_bg \
  "$part" >/dev/null 2>&1
write_part
run_qemu_cmd "echo dirindex" 120
assert_no_marker "atto: ext4 mounted sda1 at /mnt"
assert_marker_any "dir_index/htree not supported" "unsupported compat features"

echo "ext4-check: passed"
