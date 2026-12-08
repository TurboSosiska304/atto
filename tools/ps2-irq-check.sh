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


def send_hmp(sock, cmd):
    if sock is None:
        return
    try:
        sock.sendall((cmd + '\n').encode())
    except Exception:
        return


def sendkeys(sock, keys):
    for key in keys:
        send_hmp(sock, 'sendkey ' + key)
        time.sleep(0.05)

mon = connect(mon_path)
end = time.time() + 45
sent_mouse = False
sent_cmd = False
sent_exit = False

while time.time() < end:
    if mon is not None:
        _ = pump(mon)
    data = read_log()

    # Move mouse after boot to trigger IRQ12.
    if not sent_mouse and b'atto: ps2 irq mode active' in data:
        time.sleep(0.2)
        send_hmp(mon, 'mouse_move 20 10 0')
        time.sleep(0.1)
        send_hmp(mon, 'mouse_button 1')
        time.sleep(0.1)
        send_hmp(mon, 'mouse_button 0')
        time.sleep(0.1)
        send_hmp(mon, 'mouse_move -5 3 0')
        sent_mouse = True

    if not sent_cmd and b'atto# ' in data:
        time.sleep(0.2)
        sendkeys(mon, ['e', 'c', 'h', 'o', 'spc', 'p', 's', '2', 'i', 'r', 'q', 'ret'])
        sent_cmd = True

    if sent_cmd and (not sent_exit) and b'ps2irq' in data:
        time.sleep(0.2)
        sendkeys(mon, ['e', 'x', 'i', 't', 'ret'])
        sent_exit = True

    if b'atto: halting' in data:
        break
    time.sleep(0.1)

if mon is not None:
    try:
        send_hmp(mon, 'quit')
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
  "atto: ioapic isa irq1 -> gsi=" \
  "atto: ioapic isa irq12 -> gsi=" \
  "atto: ps2 irq mode active irq1=" \
  "atto: ps2 irq1 first count=1" \
  "atto: ps2 irq12 first count=1" \
  "atto# " \
  "ps2irq" \
  "atto: halting"; do
  if ! grep -q "$marker" "$clean_log"; then
    echo "ps2-irq-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

echo "ps2-irq-check: passed"
