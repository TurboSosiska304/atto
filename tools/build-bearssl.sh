#!/bin/sh
set -eu

if [ "$#" -ne 3 ]; then
  echo "usage: $0 <bearssl-src-dir> <build-dir> <sysroot-dir>" >&2
  exit 2
fi

src="$1"
build="$2"
sysroot="$3"

mkdir -p "$build"

CC=${CC:-cc}
CFLAGS="${CFLAGS:-} -O2 -march=x86-64 -mno-avx -mno-avx2 -mno-avx512f \
  -ffreestanding -nostdlib -isystem ${sysroot}/include"

make -C "$src" \
  BUILD="$build" \
  CC="$CC" \
  "CFLAGS=$CFLAGS" \
  lib

# Install headers and library into sysroot for consumers.
mkdir -p "$sysroot/include" "$sysroot/lib"
cp -a "$src/inc/." "$sysroot/include/"
cp -f "$build/libbearssl.a" "$sysroot/lib/libbearssl.a"
