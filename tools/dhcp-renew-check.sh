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
dnsmasq_log=$(mktemp)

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
  if [ -n "${dnsmasq_pid:-}" ]; then
    sudo_cmd kill "$dnsmasq_pid" 2>/dev/null || true
  fi
  "$(dirname "$0")/l2-teardown.sh" >/dev/null 2>&1 || true
  rm -f "$log" "$dnsmasq_log"
}
trap cleanup EXIT HUP INT TERM

"$(dirname "$0")/l2-teardown.sh" >/dev/null 2>&1 || true
"$(dirname "$0")/l2-setup.sh"

# Short lease (20s) so T1 renew happens at ~10s.
sudo_cmd dnsmasq \
  --conf-file=/dev/null \
  --interface=atto-br0 \
  --bind-interfaces \
  --except-interface=lo \
  --dhcp-range=10.0.2.15,10.0.2.15,255.255.255.0,20s \
  --dhcp-option=3,10.0.2.2 \
  --dhcp-option=6,10.0.2.2 \
  --port=0 \
  --log-dhcp \
  --no-daemon >"$dnsmasq_log" 2>&1 &
dnsmasq_pid=$!
sleep 1

if ! kill -0 "$dnsmasq_pid" 2>/dev/null; then
  echo "dhcp-renew-check: dnsmasq failed to start" >&2
  cat "$dnsmasq_log" >&2
  exit 1
fi

{
  sleep 3
  printf 'dhcp\r'
  sleep 6
  # Drive net_poll() after T1 (~10s lease half) so renewal is sent.
  printf 'ping 10.0.2.2\r'
  sleep 6
  printf 'ping 10.0.2.2\r'
  sleep 6
  printf 'ping 10.0.2.2\r'
  sleep 4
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
  -netdev tap,id=net0,ifname=atto-tap0,script=no,downscript=no \
  -device virtio-net-pci,netdev=net0 >"$log" 2>&1 || true

for marker in \
  "dhcp: ip=10.0.2.15" \
  "atto: dhcp renewing" \
  "atto: dhcp renewed ip=10.0.2.15"; do
  if ! grep -q "$marker" "$log"; then
    echo "dhcp-renew-check: missing marker: $marker" >&2
    cat "$log" >&2
    echo "--- dnsmasq log ---" >&2
    cat "$dnsmasq_log" >&2
    exit 1
  fi
done

echo "dhcp-renew-check: passed"
