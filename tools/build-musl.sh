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

# atto saves FPU state with FXSAVE and does not enable XSAVE/AVX, so the
# vendored libc must stay at the x86-64 baseline. Some distro toolchains
# default to a newer -march; pin it explicitly.
MUSL_ARCH_FLAGS="-O2 -march=x86-64 -mno-avx -mno-avx2 -mno-avx512f"
export CFLAGS="${CFLAGS:-} $MUSL_ARCH_FLAGS"

# Older build trees were configured with --disable-shared. musl's configure
# refuses to run over an existing config.mak, so start clean if the recorded
# command line does not ask for shared libraries. Without this, a stale tree
# builds only libc.a and the initramfs step fails looking for libc.so.
if [ -f "$build/config.mak" ] &&
  ! grep -q -- '--enable-shared' "$build/config.mak"; then
  rm -rf "$build"
  mkdir -p "$build"
fi

if [ ! -f "$build/config.mak" ]; then
  (cd "$build" && "$src/configure" \
    --prefix=/ \
    --syslibdir=/lib \
    --enable-shared)
fi

make -C "$build" -j"$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)"
make -C "$build" DESTDIR="$sysroot" install
