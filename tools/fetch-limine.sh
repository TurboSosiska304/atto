#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

version="12.11.3"
sha256="db529e27919dfac716e59992fedc7930271debc86eb584461ebea59c6ad07b7b"
url="https://github.com/Limine-Bootloader/Limine/releases/download/v${version}/limine-binary.tar.xz"

dest=${1:-"$(pwd)/external/limine"}

if [ -f "$dest/.stamp" ] && [ -x "$dest/limine" ] &&
   [ "$(cat "$dest/.stamp")" = "$version" ]; then
  exit 0
fi

for tool in curl tar make sha256sum; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "fetch-limine: missing required tool: $tool" >&2
    exit 1
  fi
done

mkdir -p "$dest"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

echo "fetch-limine: downloading Limine ${version}" >&2
curl -fsSL -o "$tmp/limine.tar.xz" "$url"

printf '%s  %s\n' "$sha256" "$tmp/limine.tar.xz" | sha256sum -c - >/dev/null

tar -xJf "$tmp/limine.tar.xz" -C "$tmp"
cp -a "$tmp/limine-binary/." "$dest/"

make -C "$dest" limine >/dev/null

printf '%s\n' "$version" > "$dest/.stamp"
echo "fetch-limine: installed into $dest" >&2
