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

timeout 90 qemu-system-x86_64 \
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


def wait_for(sock, needle, timeout=20):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if sock is not None:
            pump(sock)
        data = read_log()
        if needle in data:
            return data
        if b'atto: panicked' in data or b'atto: halting' in data:
            return data
        time.sleep(0.1)
    return read_log()


def sendkeys(sock, keys):
    if sock is None:
        return
    for key in keys:
        try:
            sock.sendall(('sendkey ' + key + '\n').encode())
        except Exception:
            return
        time.sleep(0.05)


def type_text(sock, text):
    mapping = {
        ' ': 'spc',
        '-': 'minus',
        '/': 'slash',
        '.': 'dot',
        '_': 'shift-minus',
        '=': 'equal',
        '\n': 'ret',
    }
    for ch in text:
        if ch >= 'a' and ch <= 'z':
            key = ch
        elif ch >= 'A' and ch <= 'Z':
            key = 'shift-' + ch.lower()
        elif ch >= '0' and ch <= '9':
            key = ch
        else:
            key = mapping.get(ch)
        if key is None:
            raise SystemExit('unsupported char: %r' % (ch,))
        sendkeys(sock, [key])

mon = connect(mon_path)
# wait for prompt
wait_for(mon, b'atto# ', 30)
time.sleep(0.2)

# start jobtest
type_text(mon, 'jobtest\n')
wait_for(mon, b'JOBTEST_TICK', 20)
time.sleep(0.3)

# stop it with Ctrl-Z
sendkeys(mon, ['ctrl-z'])
data = wait_for(mon, b'stopped pgid=', 20)
time.sleep(0.2)

# jobs
type_text(mon, 'jobs\n')
wait_for(mon, b'stopped pgid=', 10)
time.sleep(0.2)

# bg
type_text(mon, 'bg 1\n')
wait_for(mon, b'JOBTEST_CONT', 15)
time.sleep(0.5)

# jobs shows running
type_text(mon, 'jobs\n')
wait_for(mon, b'running pgid=', 10)
time.sleep(0.3)

# fg
type_text(mon, 'fg 1\n')
wait_for(mon, b'JOBTEST_TICK', 15)
time.sleep(0.3)

# stop again
sendkeys(mon, ['ctrl-z'])
wait_for(mon, b'stopped pgid=', 20)
time.sleep(0.2)

# kill by pid
data = read_log()
pid = None
for line in data.splitlines():
    if line.startswith(b'JOBTEST_READY pid='):
        try:
            pid = line.split()[1].split(b'=')[1].decode()
        except Exception:
            pid = None
if pid is not None:
    type_text(mon, 'kill ' + pid + ' 9\n')
else:
    type_text(mon, 'kill 2 9\n')
time.sleep(0.3)

# reap and exit
type_text(mon, 'echo JC_DONE\n')
wait_for(mon, b'JC_DONE', 10)
time.sleep(0.2)
type_text(mon, 'exit\n')
wait_for(mon, b'atto: halting', 10)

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

wait "$qemu_pid" || true

for marker in \
  "JOBTEST_READY pid=" \
  "JOBTEST_TICK" \
  "JOBTEST_STOPPING" \
  "stopped pgid=" \
  "JOBTEST_CONT" \
  "running pgid=" \
  "JC_DONE" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "job-control-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

if ! grep -q "pgid=" "$log"; then
  echo "job-control-check: missing pgid marker" >&2
  cat "$log" >&2
  exit 1
fi

echo "job-control-check: passed"
