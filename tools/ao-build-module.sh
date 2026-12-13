#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUTDIR="$1"
CC="${2:-clang}"
mkdir -p "$OUTDIR/mod"

# build ET_REL module object
"$CC" --target=x86_64-unknown-none-elf -ffreestanding -fno-builtin -fno-stack-protector \
  -fno-pic -fno-pie -mcmodel=large -mno-red-zone -mno-sse -mno-sse2 -mno-mmx -mno-80387 \
  -Wall -Wextra -Werror -c "$ROOT/modules/hello_ao/hello.c" -o "$OUTDIR/mod/hello.o"

# metadata
python3 "$ROOT/tools/ao-mkmodinfo" -o "$OUTDIR/mod/hello.modinfo" \
  --name hello --version 1.2.3 --license MPL-2.0 \
  --init atto_module_init --exit atto_module_exit \
  --export hello_ping 2>/dev/null || true

# note: hello_ping not actually exported by the object; keep modinfo minimal
python3 "$ROOT/tools/ao-mkmodinfo" -o "$OUTDIR/mod/hello.modinfo" \
  --name hello --version 1.2.3 --license MPL-2.0 \
  --init atto_module_init --exit atto_module_exit

# attach modinfo section
cp "$OUTDIR/mod/hello.o" "$OUTDIR/mod/hello.ao.unsigned"
objcopy --add-section .atto.modinfo="$OUTDIR/mod/hello.modinfo" \
  --set-section-flags .atto.modinfo=noload,readonly \
  "$OUTDIR/mod/hello.ao.unsigned"

# sign
python3 "$ROOT/tools/atto-sign" "$OUTDIR/mod/hello.ao.unsigned" \
  -o "$OUTDIR/mod/hello.ao" --key "$ROOT/tools/keys/ao-test.key" \
  --key-id fcf2f157a7687f9a1df9b90e15f2a356499927d5df98ef924b51a77581dbc070

# bad signature variant
cp "$OUTDIR/mod/hello.ao" "$OUTDIR/mod/hello-badsig.ao"
# flip a byte in the file near the end (inside sig section)
python3 - <<'PY2' "$OUTDIR/mod/hello-badsig.ao"
import sys
p=sys.argv[1]
b=bytearray(open(p,'rb').read())
# flip last byte
b[-1]^=0x01
open(p,'wb').write(b)
PY2

# malformed metadata variant (bad magic)
python3 - <<'PY2' "$OUTDIR/mod/hello.modinfo"
import sys
p=sys.argv[1]
b=bytearray(open(p,'rb').read())
b[0]^=0xff
open(p+'.bad','wb').write(b)
PY2
cp "$OUTDIR/mod/hello.o" "$OUTDIR/mod/hello-badmeta.ao"
objcopy --add-section .atto.modinfo="$OUTDIR/mod/hello.modinfo.bad"   --set-section-flags .atto.modinfo=noload,readonly   "$OUTDIR/mod/hello-badmeta.ao"

echo "ao-build-module: done"
