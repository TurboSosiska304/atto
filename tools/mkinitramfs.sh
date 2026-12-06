#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 2 ]; then
  echo "usage: $0 <source-dir> <output.cpio>" >&2
  exit 2
fi

source_dir=$1
output=$2

if ! command -v cpio >/dev/null 2>&1; then
  echo "mkinitramfs: cpio is required" >&2
  exit 1
fi

tmp=$(mktemp)
trap 'rm -f "$tmp"' EXIT HUP INT TERM

(
  cd "$source_dir"
  find . -print | LC_ALL=C sort | cpio -o -H newc --owner=0:0 --quiet > "$tmp"
)

mv "$tmp" "$output"
echo "mkinitramfs: wrote $output" >&2
