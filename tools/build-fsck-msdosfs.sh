#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 4 ]; then
  echo "usage: $0 <fsck-src-dir> <build-dir> <sysroot-dir> <target-cc>" >&2
  exit 2
fi

src="$1"
build="$2"
sysroot="$3"
target_cc="$4"

mkdir -p "$build"

crt1="$sysroot/lib/crt1.o"
crti="$sysroot/lib/crti.o"
crtn="$sysroot/lib/crtn.o"
libc="$sysroot/lib/libc.a"

for f in "$crt1" "$crti" "$crtn" "$libc"; do
  if [ ! -f "$f" ]; then
    echo "build-fsck-msdosfs: missing musl artifact: $f" >&2
    exit 1
  fi
done

"$target_cc" \
  --target=x86_64-unknown-linux-gnu \
  -static -no-pie -O2 -g -Wall \
  -march=x86-64 -mno-avx -mno-avx2 -mno-avx512f \
  -D_GNU_SOURCE -D_LARGEFILE64_SOURCE \
  -I"$src/compat" \
  -I"$src" \
  -isystem "$sysroot/include" \
  -nostdlib \
  "$crt1" "$crti" \
  "$src/boot.c" \
  "$src/check.c" \
  "$src/dir.c" \
  "$src/fat.c" \
  "$src/main.c" \
  "$src/compat/atto_compat.c" \
  "$libc" \
  "$crtn" \
  -o "$build/fsck_msdosfs.elf"
