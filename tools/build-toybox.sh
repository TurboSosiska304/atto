#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -lt 4 ] || [ "$#" -gt 5 ]; then
  echo "usage: $0 <toybox-src-dir> <build-dir> <sysroot-dir> <target-cc> [static|dynamic]" >&2
  exit 2
fi

src="$1"
build="$2"
sysroot="$3"
target_cc="$4"
link_mode=${5:-static}

if [ "$link_mode" != "static" ]; then
  echo "build-toybox: only static mode is supported" >&2
  exit 2
fi

hostcc=${HOSTCC:-}
if [ -z "$hostcc" ]; then
  if command -v cc >/dev/null 2>&1; then
    hostcc=cc
  elif command -v clang >/dev/null 2>&1; then
    hostcc=clang
  elif command -v gcc >/dev/null 2>&1; then
    hostcc=gcc
  else
    echo "build-toybox: no host compiler found" >&2
    exit 1
  fi
fi

mkdir -p "$build"
# Toybox builds in-tree (generated/). Build from a copy so the vendored
# upstream source stays untouched.
rm -rf "$build/src"
cp -a "$src" "$build/src"

cd "$build/src"

# Minimal config: start from allnoconfig and enable supported applets.
make allnoconfig HOSTCC="$hostcc" >/dev/null

python3 - <<'PY'
path='.config'
cfg=open(path).read()
enable=[
  'TOYBOX','TOYBOX_SUID','TOYBOX_LSM_NONE',
  'BASENAME','CAT','CHMOD','CP','CUT','DIRNAME','ECHO','ENV','FALSE','FIND',
  'GREP','HEAD','LS','MKDIR','MV','PRINTF','PWD','RM','RMDIR','SEQ','SH',
  'SLEEP','SORT','TAIL','TEE','TEST','TOUCH','TRUE','TR','UNIQ','WC','XARGS',
  'YES',
]
for name in enable:
    old=f'# CONFIG_{name} is not set'
    new=f'CONFIG_{name}=y'
    if old in cfg:
        cfg=cfg.replace(old,new)
    elif f'CONFIG_{name}=' not in cfg:
        cfg += new + '\n'
open(path,'w').write(cfg)
PY

yes "" | make oldconfig HOSTCC="$hostcc" >/dev/null

cflags="--target=x86_64-unknown-linux-gnu --sysroot=$sysroot \
-march=x86-64 -mno-avx -mno-avx2 -mno-avx512f \
-DATTO_TEST_MODE -D_GNU_SOURCE"
ldflags="--target=x86_64-unknown-linux-gnu --sysroot=$sysroot \
-static -no-pie -fuse-ld=lld"

rm -rf generated
CC="$target_cc" HOSTCC="$hostcc" CFLAGS="$cflags" LDFLAGS="$ldflags" \
  make toybox

if [ ! -f toybox ]; then
  echo "build-toybox: toybox binary not produced" >&2
  exit 1
fi

cp toybox "$build/toybox.elf"
