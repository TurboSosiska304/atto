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
work=$(mktemp -d "${TMPDIR:-/tmp}/atto-ext3-check.XXXXXX")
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
  echo "ext3-check: $1" >&2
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
    echo "ext3-check: missing marker: $marker" >&2
    tail -n 200 "$log" >&2 || true
    exit 1
  fi
}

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
mke2fs -q -F -b 1024 -I 128 -t ext3 \
  -O has_journal,filetype,sparse_super,large_file,ext_attr,^resize_inode,^metadata_csum,^64bit,^dir_index,^orphan_file,^huge_file,^dir_nlink,^extra_isize,^flex_bg,^quota,^project,^metadata_csum_seed \
  "$part" >/dev/null 2>&1
printf 'seed from host\n' > "$work/seed"
debugfs -w -R "write $work/seed seed.txt" "$part" >/dev/null 2>&1
dd if="$part" of="$image" bs=512 seek=2048 conv=notrunc >/dev/null 2>&1

run_qemu_cmd "ext2test" 120

for marker in \
  "atto: ext3 mounted sda1 at /mnt" \
  "ext2 file ok" \
  "ext2 dir ok" \
  "ext2test: all ok" \
  "atto: halting"; do
  assert_marker "$marker"
done

dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1
if ! e2fsck_out=$(e2fsck -fn "$part" 2>&1); then
  echo "ext3-check: e2fsck failed" >&2
  echo "$e2fsck_out" >&2
  exit 1
fi
if printf '%s\n' "$e2fsck_out" | grep -Eq "errors|corrupt|BAD"; then
  echo "ext3-check: e2fsck reported errors" >&2
  echo "$e2fsck_out" >&2
  exit 1
fi

content=$(debugfs -R "cat /hello.txt" "$part" 2>/dev/null || true)
if ! printf '%s' "$content" | grep -q "hello from ext2"; then
  echo "ext3-check: /hello.txt missing or wrong content" >&2
  printf 'got: %s\n' "$content" >&2
  exit 1
fi

echo "ext3-check: passed"
