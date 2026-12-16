#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <atto.iso>" >&2
  exit 2
fi

iso=$1
root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
pki="$root/tools/tls-test-pki"

for cmd in python3 openssl qemu-system-x86_64 mke2fs debugfs dd; do
  if ! command -v "$cmd" >/dev/null 2>&1; then
    echo "apkg-https-check: $cmd not found" >&2
    exit 1
  fi
done

work=$(mktemp -d)
log="$work/serial.log"
srvlog="$work/server.log"

cleanup() {
  if [ -n "${srv_pid:-}" ]; then
    kill "$srv_pid" 2>/dev/null || true
    wait "$srv_pid" 2>/dev/null || true
  fi
  rm -rf "$work"
}
trap cleanup EXIT HUP INT TERM

mkdir -p "$work/root1/usr/bin" "$work/root2/usr/bin" "$work/repo1" "$work/repo2" "$work/badrepo"

cat > "$work/root1/usr/bin/hello" <<'EOF'
hello v1
EOF
chmod 755 "$work/root1/usr/bin/hello"

cat > "$work/root2/usr/bin/hello" <<'EOF'
hello v2
EOF
chmod 755 "$work/root2/usr/bin/hello"

openssl genpkey -algorithm ed25519 -out "$work/apkg.key" >/dev/null 2>&1
openssl pkey -in "$work/apkg.key" -pubout -outform DER -out "$work/pub.der" \
  >/dev/null 2>&1
python3 - "$work/pub.der" "$work/pub.hex" <<'PY'
import sys
raw = open(sys.argv[1], 'rb').read()
if len(raw) == 44:
    raw = raw[-32:]
open(sys.argv[2], 'w').write(raw.hex())
PY

python3 "$root/tools/apkg-build" --root "$work/root1" --name hello \
  --version 1.0.0 --arch x86_64 --summary "Hello" -o "$work/hello-1.0.0.apkg"
python3 "$root/tools/apkg-sign" "$work/hello-1.0.0.apkg" --key "$work/apkg.key"
python3 "$root/tools/apkg-build" --root "$work/root2" --name hello \
  --version 2.0.0 --arch x86_64 --summary "Hello" -o "$work/hello-2.0.0.apkg"
python3 "$root/tools/apkg-sign" "$work/hello-2.0.0.apkg" --key "$work/apkg.key"

# Repository v1 has only 1.0.0: install selects it. Repository v2 adds
# 2.0.0: upgrade selects the newer version and rollback returns to 1.0.0.
cp "$work/hello-1.0.0.apkg" "$work/repo1/"
python3 "$root/tools/apkg-mkindex" --repo "$work/repo1" --key "$work/apkg.key"
cp "$work/hello-1.0.0.apkg" "$work/repo2/"
cp "$work/hello-2.0.0.apkg" "$work/repo2/"
python3 "$root/tools/apkg-mkindex" --repo "$work/repo2" --key "$work/apkg.key"

# Tampered repo: valid v2 index points at a tampered latest package.
cp "$work/repo2/index" "$work/badrepo/index"
cp "$work/repo2/index.sig" "$work/badrepo/index.sig"
cp "$work/hello-1.0.0.apkg" "$work/badrepo/"
python3 - "$work/repo2/hello-2.0.0.apkg" "$work/badrepo/hello-2.0.0.apkg" <<'PY'
import sys
b = bytearray(open(sys.argv[1], 'rb').read())
if len(b) > 120:
    b[-80] ^= 0xff
open(sys.argv[2], 'wb').write(b)
PY

python3 - "$pki" "$work/repo1" "$work/repo2" "$work/badrepo" >"$srvlog" 2>&1 <<'PY' &
import http.server
import os
import ssl
import sys
import threading

pki, repo1_dir, repo2_dir, bad_dir = sys.argv[1:5]


class DirHandler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *args, directory, **kwargs):
        super().__init__(*args, directory=directory, **kwargs)

    def log_message(self, fmt, *args):
        pass


class TLSServer(http.server.ThreadingHTTPServer):
    allow_reuse_address = True
    daemon_threads = True

    def __init__(self, addr, handler, cert, key):
        super().__init__(addr, handler)
        self.ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.ctx.minimum_version = ssl.TLSVersion.TLSv1_2
        self.ctx.maximum_version = ssl.TLSVersion.TLSv1_2
        self.ctx.load_cert_chain(certfile=cert, keyfile=key)

    def get_request(self):
        sock, addr = self.socket.accept()
        return self.ctx.wrap_socket(sock, server_side=True), addr

    def handle_error(self, request, client_address):
        pass


def serve(port, cert, key, directory):
    def handler(*args, **kwargs):
        return DirHandler(*args, directory=directory, **kwargs)

    httpd = TLSServer(("0.0.0.0", port), handler, cert, key)
    httpd.serve_forever()


servers = [
    (4443, os.path.join(pki, "server.pem"), os.path.join(pki, "server.key"), repo1_dir),
    (4444, os.path.join(pki, "server.pem"), os.path.join(pki, "server.key"), bad_dir),
    (4445, os.path.join(pki, "server.pem"), os.path.join(pki, "server.key"), repo2_dir),
    (4446, os.path.join(pki, "server.pem"), os.path.join(pki, "server.key"), repo2_dir),
    (4447, os.path.join(pki, "server.pem"), os.path.join(pki, "server.key"), repo2_dir),
]

for port, cert, key, directory in servers:
    t = threading.Thread(target=serve, args=(port, cert, key, directory), daemon=True)
    t.start()

print("ready", flush=True)
threading.Event().wait()
PY
srv_pid=$!

for _ in 1 2 3 4 5 6 7 8 9 10; do
  if grep -q "ready" "$srvlog" 2>/dev/null; then
    break
  fi
  sleep 1
done
if ! grep -q "ready" "$srvlog" 2>/dev/null; then
  echo "apkg-https-check: test HTTPS server did not start" >&2
  cat "$srvlog" >&2
  exit 1
fi

# Put pubkey and command script on a small ext2 disk to avoid long serial lines.
printf '%s' "$(cat "$work/pub.hex")" > "$work/pk"
dd if=/dev/zero of="$work/disk.img" bs=1048576 count=8 >/dev/null 2>&1
python3 - "$work/disk.img" <<'PY'
import struct
import sys
path = sys.argv[1]
sector = 512
size = 8 * 1024 * 1024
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
dd if="$work/disk.img" of="$work/part.img" bs=512 skip=2048 >/dev/null 2>&1
mke2fs -q -F -b 1024 -I 128 -t ext2 "$work/part.img" >/dev/null 2>&1
debugfs -w "$work/part.img" -R "write $work/pk pk" >/dev/null 2>&1

cat > "$work/t.sh" <<'CMDS'
apkg --root /tmp/r --db /tmp/db --repo https://atto.test:4443 --connect-host 10.0.2.2 --ca /etc/ssl/atto-test-ca.pem --pubkey-file /mnt/pk install hello
toybox cat /tmp/r/usr/bin/hello
apkg --root /tmp/r --db /tmp/db --repo https://atto.test:4445 --connect-host 10.0.2.2 --ca /etc/ssl/atto-test-ca.pem --pubkey-file /mnt/pk upgrade hello
toybox cat /tmp/r/usr/bin/hello
apkg --root /tmp/r --db /tmp/db --repo https://atto.test:4445 --connect-host 10.0.2.2 --ca /etc/ssl/atto-test-ca.pem --pubkey-file /mnt/pk rollback hello
toybox cat /tmp/r/usr/bin/hello
apkg --root /tmp/rbad --db /tmp/dbbad --repo https://atto.test:4444 --connect-host 10.0.2.2 --ca /etc/ssl/atto-test-ca.pem --pubkey-file /mnt/pk install hello
apkg --root /tmp/r2 --db /tmp/db2 --repo https://wrong.test:4446 --connect-host 10.0.2.2 --ca /etc/ssl/atto-test-ca.pem --pubkey-file /mnt/pk install hello
apkg --root /tmp/r3 --db /tmp/db3 --repo https://atto.test:4447 --connect-host 10.0.2.2 --ca /etc/ssl/wrongca.pem --pubkey-file /mnt/pk install hello
CMDS
debugfs -w "$work/part.img" -R "write $work/t.sh t.sh" >/dev/null 2>&1
dd if="$work/part.img" of="$work/disk.img" bs=512 seek=2048 conv=notrunc >/dev/null 2>&1

{
  sleep 10
  printf 'dhcp\r'
  sleep 10
  printf 'dash /mnt/t.sh\r'
  sleep 120
  printf 'exit\r'
} | timeout 200 qemu-system-x86_64 \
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
  -drive file="$work/disk.img",format=raw,if=none,id=disk0 \
  -device ide-hd,drive=disk0,bus=ide.0 \
  -netdev user,id=net0 \
  -device virtio-net-pci,netdev=net0 >"$log" 2>&1 || true

for marker in \
  "installed hello 1.0.0" \
  "hello v1" \
  "upgraded hello 2.0.0" \
  "hello v2" \
  "upgraded hello 1.0.0" \
  "repository package hash mismatch"; do
  if ! grep -q "$marker" "$log"; then
    echo "apkg-https-check: missing marker: $marker" >&2
    tail -n 240 "$log" >&2 || true
    exit 1
  fi
done

cert_errs=$(grep -c "https fetch failed" "$log" || true)
if [ "$cert_errs" -lt 2 ]; then
  echo "apkg-https-check: expected HTTPS cert/hostname failures, got $cert_errs" >&2
  tail -n 240 "$log" >&2 || true
  exit 1
fi

if grep -q "installed hello 1.0.0" "$log" && grep -q "installed hello 2.0.0" "$log"; then
  :
fi

# Tampered repo must not install a package (it should fail before install).
if grep -B2 -A2 "repository package hash mismatch" "$log" | grep -q "installed hello"; then
  echo "apkg-https-check: tampered package reported as installed" >&2
  tail -n 240 "$log" >&2 || true
  exit 1
fi

echo "apkg-https-check: ok"
