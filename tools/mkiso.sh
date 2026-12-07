#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 4 ]; then
  echo "usage: $0 <build-dir> <source-dir> <limine-dir> <output.iso>" >&2
  exit 2
fi

build_dir=$1
source_dir=$2
limine_dir=$3
output=$4
iso_root="$build_dir/iso_root"

for tool in xorriso; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "mkiso: missing required tool: $tool" >&2
    exit 1
  fi
done

rm -rf "$iso_root"
mkdir -p "$iso_root/boot/limine" "$iso_root/EFI/BOOT"

cp "$build_dir/atto.elf" "$iso_root/boot/atto.elf"
cp "$build_dir/initramfs.cpio" "$iso_root/boot/initramfs.cpio"
cp "$limine_dir/limine-bios.sys" "$iso_root/boot/limine/"
cp "$limine_dir/limine-bios-cd.bin" "$iso_root/boot/limine/"
cp "$limine_dir/limine-uefi-cd.bin" "$iso_root/boot/limine/"
cp "$limine_dir/BOOTX64.EFI" "$iso_root/EFI/BOOT/BOOTX64.EFI"

cat > "$iso_root/boot/limine.conf" <<'EOF'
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

rm -f "$output"

xorriso -as mkisofs \
  -b boot/limine/limine-bios-cd.bin \
  -no-emul-boot -boot-load-size 4 -boot-info-table \
  --efi-boot boot/limine/limine-uefi-cd.bin \
  -efi-boot-part --efi-boot-image --protective-msdos-label \
  "$iso_root" -o "$output" >/dev/null

"$limine_dir/limine" bios-install "$output" >/dev/null

echo "mkiso: wrote $output" >&2
