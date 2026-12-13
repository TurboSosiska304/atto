#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <atto.iso>" >&2
  exit 2
fi

for tool in qemu-system-x86_64 mke2fs debugfs python3; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "page-cache-check: missing required tool: $tool" >&2
    exit 2
  fi
done

iso=$1
image=$(mktemp)
seed=$(mktemp)
log=$(mktemp)
trap 'rm -f "$image" "$seed" "$log"' EXIT HUP INT TERM

dd if=/dev/zero of="$image" bs=1048576 count=64 >/dev/null 2>&1
mke2fs -q -F -t ext2 "$image" >/dev/null 2>&1
python3 - "$seed" <<'PY'
import sys

data = (b"atto page cache 0123456789abcdef" * 512)[:8192]
with open(sys.argv[1], "wb") as f:
    f.write(data)
PY
debugfs -w -R "write $seed /cache.bin" "$image" >/dev/null 2>&1

{
  sleep 3
  printf 'cachetest\r'
  sleep 8
  printf 'exit\r'
} | timeout 60 qemu-system-x86_64 \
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
  -drive file="$image",format=raw,if=none,id=cache0 \
  -device ide-hd,drive=cache0 >"$log" 2>&1 || true

for marker in \
  "atto: ext2 mounted sda at /mnt" \
  "cache read ok" \
  "cache reread ok" \
  "cache stats ok" \
  "cachetest: all ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "page-cache-check: missing marker: $marker" >&2
    tail -n 120 "$log" >&2 || true
    exit 1
  fi
done

if grep -q "PANIC:" "$log"; then
  echo "page-cache-check: panic during boot" >&2
  exit 1
fi

echo "page-cache-check: passed"
