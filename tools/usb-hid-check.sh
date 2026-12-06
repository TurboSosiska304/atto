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
ser_sock=$(mktemp -u)

cleanup() {
  rm -f "$log" "$mon_sock" "$ser_sock"
}
trap cleanup EXIT HUP INT TERM

timeout 60 qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -m 2G \
  -cdrom "$iso" \
  -boot d \
  -chardev socket,id=ser0,path="$ser_sock",server=on,wait=off \
  -serial chardev:ser0 \
  -monitor unix:"$mon_sock",server,nowait \
  -display none \
  -no-reboot \
  -device qemu-xhci,id=xhci \
  -device usb-kbd,bus=xhci.0 >/dev/null 2>&1 &

qemu_pid=$!

python3 - "$ser_sock" "$mon_sock" "$log" <<'PY' || true
import socket, sys, time, os, select

ser_path, mon_path, log_path = sys.argv[1], sys.argv[2], sys.argv[3]

def connect(path, timeout=10):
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

ser = connect(ser_path)
mon = connect(mon_path)
end = time.time() + 20
sent_sendkey = False
sent_exit = False
log = open(log_path, 'wb')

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

while time.time() < end:
    if ser is not None:
        data = pump(ser)
        if data:
            log.write(data)
            log.flush()
    if mon is not None:
        _ = pump(mon)

    if not sent_sendkey and time.time() > end - 15:
        # Best-effort: QEMU sendkey may target PS/2, not usb-kbd.
        if mon is not None:
            for cmd in [b"sendkey h\n", b"sendkey e\n", b"sendkey l\n", b"sendkey p\n", b"sendkey ret\n"]:
                try:
                    mon.sendall(cmd)
                except Exception:
                    pass
                time.sleep(0.05)
        sent_sendkey = True

    if not sent_exit and time.time() > end - 8:
        if ser is not None:
            try:
                ser.sendall(b"exit\r")
            except Exception:
                pass
        sent_exit = True

    if b"atto: halting" in open(log_path, 'rb').read():
        break
    time.sleep(0.1)

if mon is not None:
    try:
        mon.sendall(b"quit\n")
    except Exception:
        pass

time.sleep(0.2)
if ser is not None:
    data = pump(ser)
    if data:
        log.write(data)
        log.flush()

log.close()
for s in (ser, mon):
    if s is not None:
        try:
            s.close()
        except Exception:
            pass
PY

wait "$qemu_pid" >/dev/null 2>&1 || true

for marker in \
  "atto: usb hid keyboard configured" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "usb-hid-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

if grep -q "atto: usb hid parser ok" "$log"; then
  echo "usb-hid-check: parser self-test marker present"
fi

if grep -q "Unknown command: help" "$log" || grep -q "Built-in commands" "$log"; then
  echo "usb-hid-check: observed shell response after monitor sendkey"
else
  echo "usb-hid-check: no shell response from monitor sendkey (expected if QEMU sendkey is not routed to usb-kbd)"
fi

echo "usb-hid-check: passed (enumeration/configuration verified)"
