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

sudo_cmd() {
  if [ "$(id -u)" -eq 0 ]; then
    "$@"
    return
  fi
  if [ -n "${ATTO_SUDO_PASSWORD_FILE:-}" ]; then
    password=$(sed -n 's/^pass://p' "$ATTO_SUDO_PASSWORD_FILE")
    printf '%s\n' "$password" | sudo -S -p '' "$@"
    return
  fi
  sudo "$@"
}

cleanup() {
  sudo_cmd pkill -f "[d]hcp-test-server.py" 2>/dev/null || true
  "$(dirname "$0")/l2-teardown.sh" >/dev/null 2>&1 || true
  rm -f "$log" "$server_log"
}
trap cleanup EXIT HUP INT TERM

"$(dirname "$0")/l2-teardown.sh" >/dev/null 2>&1 || true
"$(dirname "$0")/l2-setup.sh"
sudo_cmd pkill -f "[d]hcp-test-server.py" 2>/dev/null || true

# dnsmasq clamps leases to two minutes, so use the local test server. It
# ignores unicast RENEWING requests, forcing the client through REBINDING.
sudo_cmd python3 "$(dirname "$0")/dhcp-test-server.py" \
  --server=10.0.2.2 \
  --address=10.0.2.15 \
  --lease=14 \
  --ignore-unicast-renew >"$server_log" 2>&1 &
server_pid=$!
sleep 1

if ! kill -0 "$server_pid" 2>/dev/null; then
  echo "dhcp-renew-check: test DHCP server failed to start" >&2
  cat "$server_log" >&2
  exit 1
fi

{
  sleep 3
  printf 'dhcp\r'
  # The first ping warms the ARP cache for the unicast renewal; the loop
  # drives net_poll() and tolerates the platform's actual timer rate.
  sleep 2
  printf 'ping 10.0.2.2\r'
  i=0
  while [ "$i" -lt 10 ]; do
    sleep 4
    printf 'ping 10.0.2.2\r'
    i=$((i + 1))
  done
  sleep 3
  printf 'exit\r'
} | timeout 120 qemu-system-x86_64 \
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
  -device virtio-net-pci,netdev=net0 >"$log" 2>&1 || true

for marker in \
  "dhcp: ip=10.0.2.15" \
  "atto: dhcp renewing" \
  "atto: dhcp rebinding" \
  "atto: dhcp renewed ip=10.0.2.15"; do
  if ! grep -q "$marker" "$log"; then
    echo "dhcp-renew-check: missing marker: $marker" >&2
    cat "$log" >&2
    echo "--- test DHCP server log ---" >&2
    cat "$server_log" >&2
    exit 1
  fi
done

for marker in \
  "REQUEST state=renew" \
  "REQUEST state=rebind" \
  "ACK state=rebind"; do
  if ! grep -q "$marker" "$server_log"; then
    echo "dhcp-renew-check: server missing marker: $marker" >&2
    cat "$server_log" >&2
    exit 1
  fi
done

echo "dhcp-renew-check: passed"
