#!/bin/sh
set -eu

if [ "$#" -ne 3 ]; then
  echo "usage: $0 <musl-src-dir> <build-dir> <sysroot-dir>" >&2
  exit 2
fi

src="$1"
build="$2"
sysroot="$3"

mkdir -p "$build" "$sysroot"

if [ ! -f "$build/config.mak" ]; then
  (cd "$build" && "$src/configure" \
    --prefix=/ \
    --syslibdir=/lib \
    --disable-shared)
fi

make -C "$build" -j"$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)"
make -C "$build" DESTDIR="$sysroot" install
