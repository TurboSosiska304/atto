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
pcap=$(mktemp)
trap 'rm -f "$log" "$pcap"' EXIT HUP INT TERM

check_virtio() {
  : >"$log"
  : >"$pcap"
  (
    sleep 6
    printf 'rx-proof' | nc -u -w1 127.0.0.1 10007 >/dev/null 2>&1 || true
  ) &
  nc_pid=$!

  {
    sleep 3
    printf 'udpecho\r'
    sleep 2
    printf 'ping 10.0.2.2\r'
    sleep 8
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
    -object filter-dump,id=f1,netdev=net0,file="$pcap" \
    -netdev user,id=net0,hostfwd=udp:127.0.0.1:10007-:10007 \
    -device virtio-net-pci,netdev=net0 >"$log" 2>&1 || true

  wait "$nc_pid" || true

  for marker in \
    "atto: virtio-net msix vector=" \
    "atto: virtio-net msix rx-irq=1 vector=" \
    "atto: virtio-net ready mac=" \
    "udp echo ok"; do
    if ! grep -q "$marker" "$log"; then
      echo "msi-check: virtio missing marker: $marker" >&2
      if grep -q "atto: virtio-net msix unavailable" "$log"; then
        echo "msi-check: FAIL (virtio-net MSI-X could not be enabled)" >&2
      fi
      cat "$log" >&2
      exit 1
    fi
  done
}

check_e1000() {
  : >"$log"

  {
    sleep 3
    printf 'udpecho\r'
    sleep 2
    printf 'ping 10.0.2.2\r'
    sleep 8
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
    -device e1000,netdev=net0 >"$log" 2>&1 || true

  for marker in \
    "atto: e1000 ready mac=" \
    "udp echo ok"; do
    if ! grep -q "$marker" "$log"; then
      echo "msi-check: e1000 missing marker: $marker" >&2
      cat "$log" >&2
      exit 1
    fi
  done

  if grep -q "atto: e1000 msi rx-irq=1 vector=" "$log"; then
    grep -q "atto: e1000 msi vector=" "$log" || {
      echo "msi-check: e1000 IRQ without the MSI marker" >&2
      cat "$log" >&2
      exit 1
    }
    echo "msi-check: e1000 MSI enabled and delivering RX interrupts"
  elif grep -q "atto: e1000 msi unavailable, using polling" "$log"; then
    # QEMU's 82540EM model exposes no PCI MSI capability. The driver must say
    # so and keep working through polling; e1000 MSI needs real hardware.
    echo "msi-check: e1000 MSI unavailable on this device, polling fallback verified"
  else
    echo "msi-check: e1000 did not report MSI or an explicit fallback" >&2
    cat "$log" >&2
    exit 1
  fi
}

check_virtio
check_e1000

echo "msi-check: passed"
