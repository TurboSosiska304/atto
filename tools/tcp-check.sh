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
log=$(mktemp)
server_log=$(mktemp)
server_py=$(mktemp)
trap 'kill "${server_pid:-}" 2>/dev/null || true; rm -f "$log" "$server_log" "$server_py"' EXIT HUP INT TERM

cat >"$server_py" <<'PY'
import socket
import sys

HOST = '0.0.0.0'
PORT = 12345

srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind((HOST, PORT))
srv.listen(8)
srv.settimeout(30)

count = 0
while count < 8:
    try:
        conn, _addr = srv.accept()
    except socket.timeout:
        break
    with conn:
        conn.settimeout(10)
        while True:
            try:
                data = conn.recv(4096)
            except Exception:
                break
            if not data:
                break
            try:
                conn.sendall(data)
            except Exception:
                break
    count += 1

srv.close()
PY

python3 "$server_py" >"$server_log" 2>&1 &
server_pid=$!

{
  sleep 3
  printf 'tcpecho\r'
  sleep 4
  printf 'tcpecho 10.0.2.2\r'
  sleep 6
  printf 'exit\r'
} | timeout 90 qemu-system-x86_64 \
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
  -netdev user,id=net0 \
  -device virtio-net-pci,netdev=net0 >"$log" 2>&1 || true

wait "$server_pid" 2>/dev/null || true

for marker in \
  "atto: net eth0" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "tcp-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

count=$(grep -c "tcp echo ok" "$log" || true)
if [ "$count" -lt 2 ]; then
  echo "tcp-check: expected 2 'tcp echo ok' lines, got $count" >&2
  cat "$log" >&2
  echo "--- server log ---" >&2
  cat "$server_log" >&2
  exit 1
fi

echo "tcp-check: passed"
