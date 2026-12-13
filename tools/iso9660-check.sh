#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <atto.iso>" >&2
  exit 2
fi

for tool in qemu-system-x86_64 xorriso python3 dd; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "iso9660-check: missing required tool: $tool" >&2
    exit 2
  fi
done

iso=$1
image=$(mktemp)
log=$(mktemp)
src=$(mktemp -d)

cleanup() {
  rm -rf "$image" "$log" "$src"
}
trap cleanup EXIT HUP INT TERM

mkdir -p "$src/dir"
printf 'hello from iso\n' > "$src/seed.txt"
printf 'a\n' > "$src/dir/a.txt"
printf 'b\n' > "$src/dir/b.txt"
printf 'c\n' > "$src/dir/c.txt"
printf 'long name\n' > "$src/this-is-a-long-rock-ridge-filename-for-atto.txt"
printf 'joliet\n' > "$src/Joliet Name.txt"

xorriso -as mkisofs -R -J -V ATTOISO -o "$image" "$src" >/dev/null 2>&1

{
  sleep 2
  printf 'isotest\r'
  sleep 6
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
  -drive file="$image",format=raw,if=none,id=disk0 \
  -device ide-hd,drive=disk0,bus=ide.0 >"$log" 2>&1 || true

for marker in \
  "atto: iso9660 mounted sda at /mnt" \
  "iso seed ok" \
  "iso readdir ok" \
  "iso stat ok" \
  "iso erofs ok" \
  "isotest: all ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "iso9660-check: missing marker: $marker" >&2
    tail -n 200 "$log" >&2 || true
    exit 1
  fi
done

# Negative case: corrupted PVD/truncated volume must be refused cleanly.
bad=$(mktemp)
cp "$image" "$bad"
# Corrupt the PVD signature at sector 16.
python3 - "$bad" <<'PY'
import sys
path = sys.argv[1]
with open(path, 'r+b') as f:
    f.seek(16 * 2048 + 1)
    f.write(b'XXXXX')
PY

{
  sleep 2
  printf 'exit\r'
} | timeout 30 qemu-system-x86_64 \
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
  -drive file="$bad",format=raw,if=none,id=disk0 \
  -device ide-hd,drive=disk0,bus=ide.0 >"$log" 2>&1 || true

rm -f "$bad"

if grep -q "atto: iso9660 mounted" "$log"; then
  echo "iso9660-check: corrupted image was mounted" >&2
  tail -n 200 "$log" >&2 || true
  exit 1
fi
if grep -q "PANIC:" "$log"; then
  echo "iso9660-check: corrupted image caused panic" >&2
  tail -n 200 "$log" >&2 || true
  exit 1
fi
if ! grep -q "atto: halting" "$log"; then
  echo "iso9660-check: system did not halt cleanly on corrupted image" >&2
  tail -n 200 "$log" >&2 || true
  exit 1
fi

# Truncated volume: shrink image so declared extents fall past end.
trunc=$(mktemp)
dd if="$image" of="$trunc" bs=2048 count=20 >/dev/null 2>&1

{
  sleep 2
  printf 'exit\r'
} | timeout 30 qemu-system-x86_64   -M q35   -accel tcg   -cpu max   -m 2G   -cdrom "$iso"   -boot d   -serial stdio   -monitor none   -display none   -no-reboot   -drive file="$trunc",format=raw,if=none,id=disk0   -device ide-hd,drive=disk0,bus=ide.0 >"$log" 2>&1 || true

rm -f "$trunc"

if grep -q "atto: iso9660 mounted" "$log"; then
  echo "iso9660-check: truncated image was mounted" >&2
  tail -n 200 "$log" >&2 || true
  exit 1
fi
if grep -q "PANIC:" "$log"; then
  echo "iso9660-check: truncated image caused panic" >&2
  tail -n 200 "$log" >&2 || true
  exit 1
fi
if ! grep -q "atto: halting" "$log"; then
  echo "iso9660-check: system did not halt cleanly on truncated image" >&2
  tail -n 200 "$log" >&2 || true
  exit 1
fi

echo "iso9660-check: passed"
