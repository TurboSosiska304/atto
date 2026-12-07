#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 2 ]; then
  echo "usage: $0 <atto.iso> <virtio|e1000>" >&2
  exit 2
fi

iso=$1
driver=$2
log=$(mktemp)
server_log=$(mktemp)

case "$driver" in
virtio)
  device=virtio-net-pci
  netname=eth0
  ;;
e1000)
  device=e1000
  netname=eth1
  ;;
*)
  echo "l2-check6: unknown driver: $driver" >&2
  exit 2
  ;;
esac

cleanup() {
  if [ -n "${server_pid:-}" ]; then
    kill "$server_pid" 2>/dev/null || true
  fi
  "$(dirname "$0")/l2-teardown.sh" >/dev/null 2>&1 || true
  rm -f "$log" "$server_log"
}
trap cleanup EXIT HUP INT TERM

"$(dirname "$0")/l2-teardown.sh" >/dev/null 2>&1 || true
"$(dirname "$0")/l2-setup6.sh"
python3 "$(dirname "$0")/udp6-echo-server.py" fec0::2 12345 >"$server_log" 2>&1 &
server_pid=$!
sleep 1

{
  sleep 2
  printf 'ping6 fec0::2\r'
  sleep 4
  printf 'udpecho6 fec0::2\r'
  sleep 4
  printf 'exit\r'
} | timeout 45 qemu-system-x86_64 \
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
  -netdev tap,id=net0,ifname=atto-tap0,script=no,downscript=no \
  -device "$device,netdev=net0" >"$log" 2>&1 || true

for marker in \
  "atto: net eth" \
  "atto: net $netname ipv6-global=fec0::15" \
  "ping6 reply from fec0::2" \
  "ping6 ok" \
  "udp6 echo ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "l2-check6: missing marker: $marker" >&2
    cat "$log" >&2
    cat "$server_log" >&2
    exit 1
  fi
done

echo "l2-check6: passed ($driver)"
