#!/usr/bin/env bash
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -euo pipefail

src="${1:-}"
root="${2:-}"
name="${3:-iwlwifi-8265-36.ucode}"

if [ -z "$src" ]; then
  exit 0
fi
if [ -z "$root" ]; then
  echo "install-iwlwifi-firmware: missing initramfs root" >&2
  exit 2
fi
if [ ! -f "$src" ]; then
  echo "install-iwlwifi-firmware: firmware not found: $src" >&2
  exit 2
fi

dest_dir="$root/lib/firmware"
mkdir -p "$dest_dir"

case "$src" in
  *.zst)
    if ! command -v zstd >/dev/null 2>&1; then
      echo "install-iwlwifi-firmware: zstd required to decompress $src" >&2
      exit 2
    fi
    zstd -dc -- "$src" > "$dest_dir/$name"
    ;;
  *)
    cp -- "$src" "$dest_dir/$name"
    ;;
esac

echo "install-iwlwifi-firmware: installed $dest_dir/$name"
