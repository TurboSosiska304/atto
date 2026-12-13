#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -lt 4 ] || [ "$#" -gt 5 ]; then
  echo "usage: $0 <dash-src-dir> <build-dir> <sysroot-dir> <target-cc> [static|dynamic]" >&2
  exit 2
fi

src="$1"
build="$2"
sysroot="$3"
target_cc="$4"
tools_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

hostcc=${HOSTCC:-}
if [ -z "$hostcc" ]; then
  if command -v cc >/dev/null 2>&1; then
    hostcc=cc
  elif command -v clang >/dev/null 2>&1; then
    hostcc=clang
  elif command -v gcc >/dev/null 2>&1; then
    hostcc=gcc
  else
    echo "build-dash: no host compiler found" >&2
    exit 1
  fi
fi
mkdir -p "$build"

# Generate config.h and signames.c.
"$tools_dir/dash-config.sh" "$build/config.h"
"$tools_dir/dash-signames.sh" "$build/signames.c"

# Generate token.h/token_vars.h.
(
  cd "$build"
  sh "$src/src/mktokens"
)

# Generate builtins.def, builtins.c, builtins.h.
"$hostcc" -E -x c -include "$build/config.h" \
  -D_GNU_SOURCE -DBSD=1 -DSHELL -DSMALL=1 \
  -I"$src/src" -I"$build" \
  -o "$build/builtins.def" "$src/src/builtins.def.in"
(
  cd "$build"
  sh "$src/src/mkbuiltins" "$build/builtins.def"
)

# Build host helper tools.
"$hostcc" -Wall -O2 -g -DBSD=1 -DSHELL -I"$src/src" -I"$build" \
  -o "$build/mkinit" "$src/src/mkinit.c"
"$hostcc" -Wall -O2 -g -DBSD=1 -DSHELL -I"$src/src" -I"$build" \
  -o "$build/mknodes" "$src/src/mknodes.c"
"$hostcc" -Wall -O2 -g -DBSD=1 -DSHELL -I"$src/src" -I"$build" \
  -o "$build/mksyntax" "$src/src/mksyntax.c"

# Generate nodes.c/h, syntax.c/h, init.c.
(
  cd "$build"
  cp "$src/src/nodetypes" .
  cp "$src/src/nodes.c.pat" .
  ./mknodes nodetypes nodes.c.pat
  ./mksyntax
  ./mkinit \
    "$src/src/alias.c" \
    "$src/src/arith_yacc.c" \
    "$src/src/arith_yylex.c" \
    "$src/src/cd.c" \
    "$src/src/error.c" \
    "$src/src/eval.c" \
    "$src/src/exec.c" \
    "$src/src/expand.c" \
    "$src/src/histedit.c" \
    "$src/src/input.c" \
    "$src/src/jobs.c" \
    "$src/src/mail.c" \
    "$src/src/main.c" \
    "$src/src/memalloc.c" \
    "$src/src/miscbltin.c" \
    "$src/src/mystring.c" \
    "$src/src/options.c" \
    "$src/src/parser.c" \
    "$src/src/redir.c" \
    "$src/src/show.c" \
    "$src/src/trap.c" \
    "$src/src/output.c" \
    "$src/src/bltin/printf.c" \
    "$src/src/system.c" \
    "$src/src/bltin/test.c" \
    "$src/src/bltin/times.c" \
    "$src/src/var.c"
)

link_mode=${5:-static}
crt1="$sysroot/lib/crt1.o"

if [ "$link_mode" = "dynamic" ]; then
  "$target_cc" \
    --target=x86_64-unknown-linux-gnu \
    -no-pie -O2 -g -Wall \
    -march=x86-64 -mno-avx -mno-avx2 -mno-avx512f \
    -D_GNU_SOURCE -D_LARGEFILE64_SOURCE -DBSD=1 -DSHELL -DSMALL=1 -DHAVE_CONFIG_H \
    -include "$build/config.h" \
    -I"$build" -I"$src/src" -I"$src/src/bltin" \
    -isystem "$sysroot/include" \
    -nostdlib \
    -Wl,-dynamic-linker,/lib/ld-musl-x86_64.so.1 \
    "$crt1" \
    "$sysroot/lib/crti.o" \
    "$src/src/alias.c" \
    "$src/src/arith_yacc.c" \
    "$src/src/arith_yylex.c" \
    "$src/src/cd.c" \
    "$src/src/error.c" \
    "$src/src/eval.c" \
    "$src/src/exec.c" \
    "$src/src/expand.c" \
    "$src/src/histedit.c" \
    "$src/src/input.c" \
    "$src/src/jobs.c" \
    "$src/src/mail.c" \
    "$src/src/main.c" \
    "$src/src/memalloc.c" \
    "$src/src/miscbltin.c" \
    "$src/src/mystring.c" \
    "$src/src/options.c" \
    "$src/src/output.c" \
    "$src/src/parser.c" \
    "$src/src/redir.c" \
    "$src/src/show.c" \
    "$src/src/system.c" \
    "$src/src/trap.c" \
    "$src/src/var.c" \
    "$src/src/bltin/printf.c" \
    "$src/src/bltin/test.c" \
    "$src/src/bltin/times.c" \
    "$build/builtins.c" \
    "$build/init.c" \
    "$build/nodes.c" \
    "$build/signames.c" \
    "$build/syntax.c" \
    -L"$sysroot/lib" \
    -l:libc.so \
    "$sysroot/lib/crtn.o" \
    -o "$build/dash.elf"
else
  "$target_cc" \
    --target=x86_64-unknown-linux-gnu \
    -static -no-pie -O2 -g -Wall \
    -march=x86-64 -mno-avx -mno-avx2 -mno-avx512f \
    -D_GNU_SOURCE -D_LARGEFILE64_SOURCE -DBSD=1 -DSHELL -DSMALL=1 -DHAVE_CONFIG_H \
    -include "$build/config.h" \
    -I"$build" -I"$src/src" -I"$src/src/bltin" \
    -isystem "$sysroot/include" \
    -nostdlib \
    "$sysroot/lib/crt1.o" \
    "$sysroot/lib/crti.o" \
    "$src/src/alias.c" \
    "$src/src/arith_yacc.c" \
    "$src/src/arith_yylex.c" \
    "$src/src/cd.c" \
    "$src/src/error.c" \
    "$src/src/eval.c" \
    "$src/src/exec.c" \
    "$src/src/expand.c" \
    "$src/src/histedit.c" \
    "$src/src/input.c" \
    "$src/src/jobs.c" \
    "$src/src/mail.c" \
    "$src/src/main.c" \
    "$src/src/memalloc.c" \
    "$src/src/miscbltin.c" \
    "$src/src/mystring.c" \
    "$src/src/options.c" \
    "$src/src/output.c" \
    "$src/src/parser.c" \
    "$src/src/redir.c" \
    "$src/src/show.c" \
    "$src/src/system.c" \
    "$src/src/trap.c" \
    "$src/src/var.c" \
    "$src/src/bltin/printf.c" \
    "$src/src/bltin/test.c" \
    "$src/src/bltin/times.c" \
    "$build/builtins.c" \
    "$build/init.c" \
    "$build/nodes.c" \
    "$build/signames.c" \
    "$build/syntax.c" \
    "$sysroot/lib/libc.a" \
    "$sysroot/lib/crtn.o" \
    -o "$build/dash.elf"
fi
