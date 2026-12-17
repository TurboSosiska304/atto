#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <atto.iso>" >&2
  exit 2
fi

for tool in qemu-system-x86_64 mke2fs debugfs python3 openssl dd; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "apkg-check: missing required tool: $tool" >&2
    exit 2
  fi
done

iso=$1
work=$(mktemp -d)
image="$work/disk.img"
part="$work/part.img"
log="$work/serial.log"

cleanup() {
  rm -rf "$work"
}
trap cleanup EXIT HUP INT TERM

mkdir -p "$work/root1/usr/bin" "$work/root2/usr/bin" "$work/repo"

cat > "$work/root1/usr/bin/hello" <<'EOF'
hello v1
EOF
chmod 755 "$work/root1/usr/bin/hello"

cat > "$work/root2/usr/bin/hello" <<'EOF'
hello v2
EOF
chmod 755 "$work/root2/usr/bin/hello"

openssl genpkey -algorithm ed25519 -out "$work/apkg.key" >/dev/null 2>&1
openssl pkey -in "$work/apkg.key" -pubout -outform DER -out "$work/pub.der" >/dev/null 2>&1
python3 - "$work/pub.der" "$work/pub.hex" <<'PY'
import sys
raw = open(sys.argv[1], 'rb').read()
# Ed25519 SubjectPublicKeyInfo is 12-byte prefix + 32-byte key
if len(raw) == 44:
    raw = raw[-32:]
open(sys.argv[2], 'w').write(raw.hex())
PY

python3 "$(dirname "$0")/apkg-build" --root "$work/root1" --name hello --version 1.0.0 --arch x86_64 --summary "Hello" -o "$work/hello-1.0.0.apkg"
python3 "$(dirname "$0")/apkg-sign" "$work/hello-1.0.0.apkg" --key "$work/apkg.key"
python3 "$(dirname "$0")/apkg-build" --root "$work/root2" --name hello --version 2.0.0 --arch x86_64 --summary "Hello" -o "$work/hello-2.0.0.apkg"
python3 "$(dirname "$0")/apkg-sign" "$work/hello-2.0.0.apkg" --key "$work/apkg.key"

cp "$work/hello-1.0.0.apkg" "$work/repo/"
cp "$work/hello-2.0.0.apkg" "$work/repo/"
cp "$work/pub.hex" "$work/repo/trusted.pub"
python3 "$(dirname "$0")/apkg-mkindex" --repo "$work/repo" --key "$work/apkg.key"

# tampered package (flip a byte in payload area)
python3 - "$work/repo/hello-1.0.0.apkg" "$work/bad.apkg" <<'PY'
import sys
b = bytearray(open(sys.argv[1], 'rb').read())
# flip a byte near end of payload (before signature)
if len(b) > 120:
    b[-80] ^= 0xff
open(sys.argv[2], 'wb').write(b)
PY

# bad dependency package and dependency-conflict package
mkdir -p "$work/rootdep/usr/bin"
echo "dep" > "$work/rootdep/usr/bin/dep"
python3 "$(dirname "$0")/apkg-build" --root "$work/rootdep" --name needsmissing --version 1.0.0 --arch x86_64 --summary "Needs missing" --depend "missingdep>=1.0.0" -o "$work/repo/needsmissing-1.0.0.apkg"
python3 "$(dirname "$0")/apkg-sign" "$work/repo/needsmissing-1.0.0.apkg" --key "$work/apkg.key"
python3 "$(dirname "$0")/apkg-build" --root "$work/rootdep" --name conflict --version 1.0.0 --arch x86_64 --summary "Needs newer hello" --depend "hello=2.0.0" -o "$work/repo/conflict-1.0.0.apkg"
python3 "$(dirname "$0")/apkg-sign" "$work/repo/conflict-1.0.0.apkg" --key "$work/apkg.key"
python3 "$(dirname "$0")/apkg-mkindex" --repo "$work/repo" --key "$work/apkg.key"

dd if=/dev/zero of="$image" bs=1048576 count=64 >/dev/null 2>&1
python3 - "$image" <<'PY'
import struct
import sys
path = sys.argv[1]
sector = 512
size = 64 * 1024 * 1024
with open(path, 'r+b') as f:
    img = bytearray(f.read())
    start = 2048
    count = (size // sector) - start
    off = 446
    struct.pack_into('<B', img, off + 0, 0x00)
    struct.pack_into('<B', img, off + 4, 0x83)
    struct.pack_into('<I', img, off + 8, start)
    struct.pack_into('<I', img, off + 12, count)
    struct.pack_into('<H', img, 510, 0xAA55)
    f.seek(0)
    f.write(img)
PY

dd if="$image" of="$part" bs=512 skip=2048 >/dev/null 2>&1
mke2fs -q -F -b 1024 -I 128 -t ext2 "$part" >/dev/null 2>&1

# copy repo into ext2 image (short paths for atto tty line limits)
for f in "$work"/repo/*; do
  b=$(basename "$f")
  debugfs -w "$part" -R "write $f $b" >/dev/null 2>&1
done
debugfs -w "$part" -R "write $work/bad.apkg bad.apkg" >/dev/null 2>&1
debugfs -w "$part" -R "write $work/repo/trusted.pub pk" >/dev/null 2>&1

cat > "$work/t.sh" <<'SCRIPT'
apkg --root /mnt --db /mnt/db --repo /mnt --pubkey-file /mnt/pk install /mnt/hello-1.0.0.apkg
toybox cat /mnt/usr/bin/hello
apkg --root /mnt --db /mnt/db --repo /mnt --pubkey-file /mnt/pk list
apkg --root /mnt --db /mnt/db --repo /mnt --pubkey-file /mnt/pk search hello
apkg --root /mnt --db /mnt/db --repo /mnt --pubkey-file /mnt/pk install conflict
apkg --root /mnt --db /mnt/db --repo /mnt --pubkey-file /mnt/pk upgrade hello
toybox cat /mnt/usr/bin/hello
apkg --root /mnt --db /mnt/db --repo /mnt --pubkey-file /mnt/pk rollback hello
toybox cat /mnt/usr/bin/hello
apkg --root /mnt --db /mnt/db --repo /mnt --pubkey-file /mnt/pk remove hello
apkg --root /mnt --db /mnt/db --repo /mnt --pubkey-file /mnt/pk install /mnt/bad.apkg
apkg --root /mnt --db /mnt/db --repo /mnt --pubkey-file /mnt/pk install needsmissing
SCRIPT
debugfs -w "$part" -R "write $work/t.sh t.sh" >/dev/null 2>&1
dd if="$part" of="$image" bs=512 seek=2048 conv=notrunc >/dev/null 2>&1

{
  sleep 4
  printf 'dash /mnt/t.sh\r'
  sleep 20
  printf 'exit\r'
} | timeout 180 qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -m 2G \
  -cdrom "$iso" \
  -boot d \
  -serial stdio \
  -monitor none \
  -display none \
  -no-reboot \
  -drive file="$image",format=raw,if=none,id=disk0 \
  -device ide-hd,drive=disk0,bus=ide.0 >"$log" 2>&1 || true

for marker in \
  "installed hello 1.0.0" \
  "hello v1" \
  "hello 1.0.0" \
  "hello 2.0.0 (x86_64)" \
  "dependency conflict: conflict" \
  "upgraded hello 2.0.0" \
  "hello v2" \
  "upgraded hello 1.0.0" \
  "removed hello" \
  "missing dependency"; do
  if ! grep -q "$marker" "$log"; then
    echo "apkg-check: missing marker: $marker" >&2
    tail -n 200 "$log" >&2 || true
    exit 1
  fi
done

if ! grep -q "signature verification failed" "$log" && ! grep -q "payload hash mismatch" "$log" && ! grep -q "file hash mismatch" "$log"; then
  echo "apkg-check: missing tamper rejection marker" >&2
  tail -n 200 "$log" >&2 || true
  exit 1
fi

# tampered must not install
if grep -q "installed hello-tampered" "$log"; then
  echo "apkg-check: tampered package was installed" >&2
  exit 1
fi

echo "apkg-check: ok"
