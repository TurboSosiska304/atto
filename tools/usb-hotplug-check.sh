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

timeout 120 qemu-system-x86_64 \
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
  -netdev user,id=usbnet0 \
  -device qemu-xhci,id=xhci \
  -device usb-hub,id=hub,bus=xhci.0,port=1 >/dev/null 2>&1 &

qemu_pid=$!

python3 - "$ser_sock" "$mon_sock" "$log" <<'PY' || true
import os, socket, sys, time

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


def send_line(sock, text):
    if sock is None:
        return
    try:
        sock.sendall((text + '\n').encode())
    except Exception:
        pass

ser = connect(ser_path)
mon = connect(mon_path)
log = open(log_path, 'wb')
end = time.time() + 90
state = 0
last_action = 0

while time.time() < end:
    if ser is not None:
        data = pump(ser)
        if data:
            log.write(data)
            log.flush()
    if mon is not None:
        _ = pump(mon)

    text = open(log_path, 'rb').read()
    now = time.time()

    if state == 0 and b'atto:' in text and b'> ' in text:
        # Hot-add USB network device behind hub.
        send_line(mon, 'device_add usb-net,netdev=usbnet0,id=unet1,bus=xhci.0,port=1.2')
        last_action = now
        state = 1
    elif state == 1 and b'atto: usb net usb' in text:
        # Give network stack a moment then configure.
        if now - last_action > 2:
            try:
                ser.sendall(b'dhcp usb0\r')
            except Exception:
                pass
            last_action = now
            state = 2
    elif state == 2 and b'dhcp: ip=' in text:
        if now - last_action > 1:
            try:
                ser.sendall(b'ping 10.0.2.2\r')
            except Exception:
                pass
            last_action = now
            state = 3
    elif state == 3 and (b'ping reply from 10.0.2.2' in text or b'ping timeout' in text):
        # Hot-add keyboard behind hub.
        send_line(mon, 'device_add usb-kbd,id=ukbd1,bus=xhci.0,port=1.3')
        last_action = now
        state = 4
    elif state == 4 and b'atto: usb hid keyboard configured' in text:
        if now - last_action > 1:
            try:
                ser.sendall(b'exit\r')
            except Exception:
                pass
            last_action = now
            state = 5
    elif state == 5 and b'atto: halting' in text:
        break

    # Fallback: if prompt seen but no usb net yet, retry after delay.
    if state == 1 and now - last_action > 15:
        send_line(mon, 'device_add usb-net,netdev=usbnet0,id=unet1,bus=xhci.0,port=1.2')
        last_action = now

    if state >= 2 and state < 5 and now - last_action > 40:
        # don't hang forever
        try:
            ser.sendall(b'exit\r')
        except Exception:
            pass
        state = 5
        last_action = now

    time.sleep(0.1)

if mon is not None:
    try:
        mon.sendall(b'quit\n')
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
  "atto: usb hub ports=" \
  "atto: usb net usb0 mac=" \
  "dhcp: ip=" \
  "ping reply from 10.0.2.2" \
  "atto: usb hid keyboard configured" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "usb-hotplug-check: missing marker: $marker" >&2
    echo "usb-hotplug-check: usb markers seen:" >&2
    grep "atto: usb" "$log" >&2 || true
    cat "$log" >&2
    exit 1
  fi
done

echo "usb-hotplug-check: passed"
