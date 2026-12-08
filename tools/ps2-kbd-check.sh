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
mon_sock=$(mktemp -u)

cleanup() {
  rm -f "$log" "$mon_sock"
}
trap cleanup EXIT HUP INT TERM

timeout 60 qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -m 2G \
  -cdrom "$iso" \
  -boot d \
  -serial file:"$log" \
  -monitor unix:"$mon_sock",server,nowait \
  -display none \
  -no-reboot >/dev/null 2>&1 &

qemu_pid=$!

python3 - "$mon_sock" "$log" <<'PY' || true
import os
import socket
import sys
import time

mon_path, log_path = sys.argv[1], sys.argv[2]

def connect(path, timeout=15):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if os.path.exists(path):
            try:
                s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                s.settimeout(1)
                s.connect(path)
                s.setblocking(False)
                return s
            except Exception:
                pass
        time.sleep(0.1)
    return None


def pump(sock):
    if sock is None:
        return b''
    data = b''
    while True:
        try:
            chunk = sock.recv(4096)
        except BlockingIOError:
            break
        except Exception:
            break
        if not chunk:
            break
        data += chunk
    return data


def read_log():
    try:
        with open(log_path, 'rb') as f:
            return f.read()
    except Exception:
        return b''


def sendkeys(sock, keys):
    for key in keys:
        try:
            sock.sendall(('sendkey ' + key + '\n').encode())
        except Exception:
            return
        time.sleep(0.05)

mon = connect(mon_path)
end = time.time() + 45
sent_cmd = False
sent_exit = False

while time.time() < end:
    if mon is not None:
        _ = pump(mon)
    data = read_log()
    if not sent_cmd and b'atto# ' in data:
        time.sleep(0.2)
        sendkeys(mon, ['e', 'c', 'h', 'o', 'spc', 'p', 's', '2', 'o', 'k', 'ret'])
        sent_cmd = True
    if sent_cmd and (not sent_exit) and b'ps2ok' in data:
        time.sleep(0.2)
        sendkeys(mon, ['e', 'x', 'i', 't', 'ret'])
        sent_exit = True
    if b'atto: halting' in data:
        break
    time.sleep(0.1)

if mon is not None:
    try:
        mon.sendall(b'quit\n')
    except Exception:
        pass
    try:
        mon.close()
    except Exception:
        pass
PY

wait "$qemu_pid" >/dev/null 2>&1 || true

clean_log=$(mktemp)
trap 'rm -f "$log" "$mon_sock" "$clean_log"' EXIT HUP INT TERM
tr -d '\r' < "$log" > "$clean_log"

for marker in \
  "atto: ps2 kbd ready" \
  "atto# " \
  "ps2ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$clean_log"; then
    echo "ps2-kbd-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

echo "ps2-kbd-check: passed"
