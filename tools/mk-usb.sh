#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 4 ]; then
  echo "usage: $0 <build-dir> <source-dir> <limine-dir> <output.img>" >&2
  exit 2
fi

build_dir=$1
source_dir=$2
limine_dir=$3
output=$4

for tool in sfdisk mkfs.vfat mcopy mmd; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "mk-usb: missing required tool: $tool" >&2
    exit 1
  fi
done

if [ ! -f "$build_dir/atto.elf" ]; then
  echo "mk-usb: missing $build_dir/atto.elf" >&2
  exit 1
fi
if [ ! -f "$build_dir/initramfs.cpio" ]; then
  echo "mk-usb: missing $build_dir/initramfs.cpio" >&2
  exit 1
fi
if [ ! -f "$limine_dir/BOOTX64.EFI" ]; then
  echo "mk-usb: missing $limine_dir/BOOTX64.EFI" >&2
  exit 1
fi

work=$(mktemp -d "${TMPDIR:-/tmp}/atto-mkusb.XXXXXX")
cleanup() {
  rm -rf "$work"
}
trap cleanup EXIT HUP INT TERM

img_size_mb=${ATTO_USB_SIZE_MB:-64}
esp_offset_sectors=2048
esp_offset_bytes=$((esp_offset_sectors * 512))

mkdir -p "$work/boot/limine" "$work/EFI/BOOT"
cp "$build_dir/atto.elf" "$work/boot/atto.elf"
cp "$build_dir/initramfs.cpio" "$work/boot/initramfs.cpio"
cp "$limine_dir/BOOTX64.EFI" "$work/EFI/BOOT/BOOTX64.EFI"
cp "$limine_dir/limine-bios.sys" "$work/boot/limine/" 2>/dev/null || true

cat > "$work/boot/limine.conf" <<'EOF'
timeout: 0
serial: yes
resolution: 1024x768
default_entry: 1

/atto
    protocol: limine
    path: boot():/boot/atto.elf
    module_path: boot():/boot/initramfs.cpio
    min_paging_mode: 4level
    max_paging_mode: 4level
    kaslr: yes
EOF

cp "$work/boot/limine.conf" "$work/limine.conf"
cp "$work/boot/limine.conf" "$work/EFI/BOOT/limine.conf"

rm -f "$output"
dd if=/dev/zero of="$output" bs=1M count="$img_size_mb" status=none

# GPT with a single EFI System Partition.
sfdisk "$output" >/dev/null <<EOF
label: gpt
unit: sectors
first-lba: 2048

start=${esp_offset_sectors}, type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, name=ATTO_ESP, bootable
EOF

esp_sectors=$(sfdisk -J "$output" | python3 -c '
import json,sys
data=json.load(sys.stdin)
parts=data["partitiontable"]["partitions"]
print(parts[0]["size"])
')

esp_image="$work/esp.fat"
dd if=/dev/zero of="$esp_image" bs=512 count="$esp_sectors" status=none
mkfs.vfat -F 32 -n ATTOEFI "$esp_image" >/dev/null

mmd -i "$esp_image" ::/boot
mmd -i "$esp_image" ::/boot/limine
mmd -i "$esp_image" ::/EFI
mmd -i "$esp_image" ::/EFI/BOOT

mcopy -i "$esp_image" "$work/boot/atto.elf" ::/boot/atto.elf
mcopy -i "$esp_image" "$work/boot/initramfs.cpio" ::/boot/initramfs.cpio
mcopy -i "$esp_image" "$work/boot/limine.conf" ::/boot/limine.conf
mcopy -i "$esp_image" "$work/limine.conf" ::/limine.conf
mcopy -i "$esp_image" "$work/EFI/BOOT/BOOTX64.EFI" ::/EFI/BOOT/BOOTX64.EFI
mcopy -i "$esp_image" "$work/EFI/BOOT/limine.conf" ::/EFI/BOOT/limine.conf

if [ -f "$work/boot/limine/limine-bios.sys" ]; then
  mcopy -i "$esp_image" "$work/boot/limine/limine-bios.sys" ::/boot/limine/limine-bios.sys
fi

dd if="$esp_image" of="$output" bs=512 seek="$esp_offset_sectors" conv=notrunc status=none

echo "mk-usb: wrote $output" >&2
