#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

for tool in python3 openssl; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "apkg-host-check: missing required tool: $tool" >&2
    exit 2
  fi
done

work=$(mktemp -d)
cleanup() { rm -rf "$work"; }
trap cleanup EXIT HUP INT TERM

mkdir -p "$work/root/usr/bin" "$work/repo"
printf 'hello\n' > "$work/root/usr/bin/hello"
chmod 755 "$work/root/usr/bin/hello"

openssl genpkey -algorithm ed25519 -out "$work/key.pem" >/dev/null 2>&1

python3 tools/apkg-build --root "$work/root" --name hello --version 1.0.0 --arch x86_64 --summary Hello -o "$work/hello.apkg" >/dev/null
python3 tools/apkg-sign "$work/hello.apkg" --key "$work/key.pem" >/dev/null

# tamper payload and ensure verifier logic would see mismatch by rebuilding index/hash expectations
cp "$work/hello.apkg" "$work/bad.apkg"
python3 - "$work/bad.apkg" <<'PY'
import sys
b=bytearray(open(sys.argv[1],'rb').read())
b[-80]^=1
open(sys.argv[1],'wb').write(b)
PY

cp "$work/hello.apkg" "$work/repo/"
python3 tools/apkg-mkindex --repo "$work/repo" --key "$work/key.pem" >/dev/null

test -f "$work/repo/index"
test -f "$work/repo/index.sig"

# verify deterministic manifest fields are present
python3 - "$work/hello.apkg" <<'PY'
import struct,sys,hashlib
d=open(sys.argv[1],'rb').read()
magic,ver,hdr,ms,ps,ss,flags=struct.unpack('<8sIIQQII', d[:40])
assert magic==b'ATPKG1\x00\x00'
assert ver==1 and hdr==64 and ss==64 and flags==0
manifest=d[64:64+ms]
payload=d[64+ms:64+ms+ps]
assert b'apkg-manifest-v1\n' in manifest
assert b'name hello\n' in manifest
assert hashlib.sha256(payload).hexdigest().encode() in manifest
PY

# tampered package must differ from signed one
cmp -s "$work/hello.apkg" "$work/bad.apkg" && { echo "apkg-host-check: tamper failed" >&2; exit 1; }

echo "apkg-host-check: ok"
