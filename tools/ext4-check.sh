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
image=$(mktemp)
part=$(mktemp)
log=$(mktemp)

cleanup() { rm -f "$image" "$part" "$log" "${part}.seed" "${part}.hello"; }
trap cleanup EXIT HUP INT TERM

make_disk() {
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
}

extract_part() { dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1; }
write_part() { dd if="$part" of="$image" bs=512 seek=2048 conv=notrunc >/dev/null 2>&1; }

run_qemu_cmd() {
  cmd="$1"
  timeout_s="$2"
  {
    sleep 2
    printf '%s\r' "$cmd"
    sleep 6
    printf 'exit\r'
  } | timeout "$timeout_s" qemu-system-x86_64 \
    -M q35 -accel tcg -cpu max -m 2G \
    -cdrom "$iso" -boot d -serial stdio -monitor none -display none -no-reboot \
    -drive file="$image",format=raw,if=none,id=disk0 \
    -device ide-hd,drive=disk0,bus=ide.0 >"$log" 2>&1 || true
}

assert_marker() {
  marker="$1"
  if ! grep -q "$marker" "$log"; then
    echo "ext4-check: missing marker: $marker" >&2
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

# Case 1: clean ext4 (supported features, no dir_index/metadata_csum/64bit)
make_disk
extract_part
mke2fs -q -F -b 1024 -I 256 -t ext4 -O extent,filetype,sparse_super,large_file,extra_isize,has_journal,ext_attr,resize_inode,^metadata_csum,^64bit,^dir_index,^huge_file,^orphan_file,^flex_bg,^casefold,^encrypt,^verity,^ea_inode,^inline_data "$part" >/dev/null 2>&1
printf 'seed from host\n' > "${part}.seed"
debugfs -w -R "write ${part}.seed seed.txt" "$part" >/dev/null 2>&1
write_part
run_qemu_cmd "ext4test" 60
assert_marker "atto: ext4 mounted sda1 at /mnt"
assert_marker "ext4test: ok"
assert_marker "atto: halting"
extract_part
e2fsck_out=$(e2fsck -fn "$part" 2>&1) || { echo "ext4-check: e2fsck failed" >&2; echo "$e2fsck_out" >&2; exit 1; }
echo "$e2fsck_out" | grep -Eq "errors|corrupt|BAD" && { echo "ext4-check: e2fsck reported errors" >&2; echo "$e2fsck_out" >&2; exit 1; }
content=$(debugfs -R "cat /hello.txt" "$part" 2>/dev/null || true)
printf '%s' "$content" | grep -q "hello from ext4" || { echo "ext4-check: /hello.txt missing or wrong" >&2; exit 1; }

# Case 2: ext4 with 64bit/flex_bg/extent (supported subset)
make_disk
extract_part
mke2fs -q -F -b 4096 -I 256 -t ext4 -O extent,filetype,sparse_super,large_file,extra_isize,has_journal,ext_attr,resize_inode,64bit,flex_bg,^metadata_csum,^dir_index,^huge_file,^orphan_file,^casefold,^encrypt,^verity,^ea_inode,^inline_data "$part" >/dev/null 2>&1
printf 'seed from host\n' > "${part}.seed"
debugfs -w -R "write ${part}.seed seed.txt" "$part" >/dev/null 2>&1
write_part
run_qemu_cmd "ext4test" 60
assert_marker "atto: ext4 mounted sda1 at /mnt"
assert_marker "ext4test: ok"
extract_part
e2fsck_out=$(e2fsck -fn "$part" 2>&1) || { echo "ext4-check: e2fsck failed (64bit)" >&2; echo "$e2fsck_out" >&2; exit 1; }

# Case 3: default ext4 metadata_csum refused cleanly
make_disk
extract_part
mke2fs -q -F -b 4096 -I 256 -t ext4 -O metadata_csum "$part" >/dev/null 2>&1
write_part
run_qemu_cmd "echo noext4" 40
assert_no_marker "atto: ext4 mounted sda1 at /mnt"
assert_marker "ext4: unsupported ro_compat METADATA_CSUM"
assert_marker "ext2test: all ok" || true

# Case 4: dirty journal / RECOVER refused before any write
make_disk
extract_part
mke2fs -q -F -b 1024 -I 256 -t ext4 -O extent,filetype,sparse_super,large_file,extra_isize,has_journal,ext_attr,resize_inode,^metadata_csum,^64bit,^dir_index,^huge_file,^orphan_file,^flex_bg "$part" >/dev/null 2>&1
# set needs_recovery (s_start != 0) in journal superblock (block 0 of journal inode)
python3 - "$part" <<'PY'
import struct,sys
p=sys.argv[1]
data=bytearray(open(p,'rb').read())
# read superblock
sb=data[1024:2048]
if struct.unpack_from('<H',sb,56)[0] != 0xEF53: raise SystemExit('bad sb')
block_size=1024<<struct.unpack_from('<I',sb,24)[0]
journal_inum=struct.unpack_from('<I',sb,236)[0]
inode_size=struct.unpack_from('<H',sb,88)[0] or 128
first_ino=struct.unpack_from('<I',sb,84)[0]
inodes_per_group=struct.unpack_from('<I',sb,40)[0]
# group desc 0
gd_off=block_size*(2 if block_size==1024 else 1)
inode_table=struct.unpack_from('<I',data,gd_off+8)[0]
idx=journal_inum-1
ino_off=inode_table*block_size + idx*inode_size
# extents? read i_block
i_block=data[ino_off+40:ino_off+100]
eh_magic=struct.unpack_from('<H',i_block,0)[0]
if eh_magic==0xF30A:
    # depth 0 first extent
    ee_start_hi=struct.unpack_from('<H',i_block,12+6)[0]
    ee_start_lo=struct.unpack_from('<I',i_block,12+8)[0]
    j0=((ee_start_hi<<32)|ee_start_lo)*block_size
else:
    # direct block 0
    b0=struct.unpack_from('<I',i_block,0)[0]
    j0=b0*block_size
# set s_start (offset 28) to 1 and s_sequence (24) to 2 in journal superblock (big-endian fields)
data[j0+24:j0+28]=struct.pack('>I',2)
data[j0+28:j0+32]=struct.pack('>I',1)
open(p,'wb').write(data)
print('dirty journal set')
PY
write_part
run_qemu_cmd "echo dirty" 40
assert_no_marker "atto: ext4 mounted sda1 at /mnt"
assert_marker "ext4: mount refused: journal needs recovery"
assert_marker "ext2test: all ok" || true

# Case 5: dir_index refused
make_disk
extract_part
mke2fs -q -F -b 1024 -I 256 -t ext4 -O extent,filetype,sparse_super,large_file,extra_isize,has_journal,ext_attr,resize_inode,dir_index,^metadata_csum,^64bit,^huge_file,^orphan_file,^flex_bg "$part" >/dev/null 2>&1
write_part
run_qemu_cmd "echo dirindex" 40
assert_no_marker "atto: ext4 mounted sda1 at /mnt"
assert_marker "dir_index/htree not supported" || assert_marker "unsupported compat features"
assert_marker "ext2test: all ok" || true

echo "ext4-check: passed"
