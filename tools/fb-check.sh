#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
  echo "usage: $0 <boot-image> [bios|uefi]" >&2
  exit 2
fi

image=$1
firmware=${2:-${ATTO_QEMU_FIRMWARE:-bios}}
serial=$(mktemp)
monitor=$(mktemp)
screenshot=$(mktemp --suffix=.ppm)
tmp_vars=""

cleanup() {
  rm -f "$serial" "$monitor" "$screenshot"
  if [ -n "$tmp_vars" ] && [ -f "$tmp_vars" ]; then
    rm -f "$tmp_vars"
  fi
}
trap cleanup EXIT HUP INT TERM

qemu_extra=""
case "$firmware" in
bios)
  ;;
uefi)
  ovmf_code=${ATTO_QEMU_OVMF_CODE:-}
  ovmf_vars=${ATTO_QEMU_OVMF_VARS:-}
  if [ -z "$ovmf_code" ]; then
    for candidate in \
      /usr/share/OVMF/x64/OVMF_CODE.4m.fd \
      /usr/share/OVMF/OVMF_CODE_4M.fd \
      /usr/share/edk2/x64/OVMF_CODE.4m.fd \
      /usr/share/edk2/ovmf/OVMF_CODE.fd \
      /usr/share/OVMF/OVMF_CODE.fd; do
      if [ -f "$candidate" ]; then
        ovmf_code=$candidate
        break
      fi
    done
  fi
  if [ -z "$ovmf_vars" ]; then
    for candidate in \
      /usr/share/OVMF/x64/OVMF_VARS.4m.fd \
      /usr/share/OVMF/OVMF_VARS_4M.fd \
      /usr/share/edk2/x64/OVMF_VARS.4m.fd \
      /usr/share/edk2/ovmf/OVMF_VARS.fd \
      /usr/share/OVMF/OVMF_VARS.fd; do
      if [ -f "$candidate" ]; then
        ovmf_vars=$candidate
        break
      fi
    done
  fi
  if [ -z "$ovmf_code" ] || [ ! -f "$ovmf_code" ]; then
    echo "fb-check: OVMF CODE firmware not found" >&2
    exit 1
  fi
  if [ -z "$ovmf_vars" ] || [ ! -f "$ovmf_vars" ]; then
    echo "fb-check: OVMF VARS firmware not found" >&2
    exit 1
  fi
  tmp_vars=$(mktemp "${TMPDIR:-/tmp}/atto-ovmf-vars.XXXXXX.fd")
  cp "$ovmf_vars" "$tmp_vars"
  qemu_extra="-drive if=pflash,format=raw,readonly=on,file=$ovmf_code -drive if=pflash,format=raw,file=$tmp_vars"
  ;;
*)
  echo "fb-check: unknown firmware: $firmware" >&2
  exit 2
  ;;
esac

boot_args="-cdrom $image -boot d"
boot_delay=2
if [ "$firmware" = "uefi" ]; then
  boot_delay=12
fi

# shellcheck disable=SC2086
{
  sleep "$boot_delay"
  i=0
  while [ "$i" -lt 30 ]; do
    if grep -q "atto# " "$serial" 2>/dev/null; then
      break
    fi
    sleep 1
    i=$((i + 1))
  done
  printf 'sendkey p\n'
  sleep 0.15
  printf 'sendkey w\n'
  sleep 0.15
  printf 'sendkey d\n'
  sleep 0.15
  printf 'sendkey ret\n'
  sleep 1
  printf 'screendump %s\n' "$screenshot"
  sleep 1
  printf 'sendkey e\n'
  sleep 0.15
  printf 'sendkey x\n'
  sleep 0.15
  printf 'sendkey i\n'
  sleep 0.15
  printf 'sendkey t\n'
  sleep 0.15
  printf 'sendkey ret\n'
  sleep 3
  printf 'quit\n'
} | timeout 60 qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -m 2G \
  $qemu_extra \
  $boot_args \
  -serial "file:$serial" \
  -monitor stdio \
  -display none \
  -no-reboot >"$monitor" 2>&1 || true

for marker in \
  "atto: framebuffer " \
  "atto# " \
  "atto: halting"; do
  if ! grep -q "$marker" "$serial"; then
    echo "fb-check: missing serial marker: $marker" >&2
    cat "$serial" >&2
    exit 1
  fi
done

if grep -q "atto: no usable framebuffer" "$serial"; then
  echo "fb-check: framebuffer was not usable" >&2
  cat "$serial" >&2
  exit 1
fi

if [ ! -s "$screenshot" ]; then
  echo "fb-check: screendump was not created" >&2
  cat "$monitor" >&2
  exit 1
fi

if ! python3 - "$screenshot" <<'PY'
import sys

path = sys.argv[1]
data = open(path, "rb").read()
lines = data.split(b"\n", 3)
if len(lines) != 4 or lines[0] != b"P6":
    raise SystemExit("not a P6 PPM")
width, height = map(int, lines[1].split())
pixels = lines[3]
bright = 0
for index in range(0, min(len(pixels), width * height * 3), 3):
    if pixels[index] > 100 and pixels[index + 1] > 100 and pixels[index + 2] > 100:
        bright += 1
if bright < 5000:
    raise SystemExit(f"framebuffer looks blank (bright pixels: {bright})")
print(f"fb-check: {width}x{height}, bright pixels={bright}")
PY
then
  echo "fb-check: framebuffer contents did not pass" >&2
  exit 1
fi

echo "fb-check: passed ($firmware)"
