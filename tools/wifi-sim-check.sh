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
trap 'rm -f "$log"' EXIT HUP INT TERM

set +e
"$(dirname "$0")/run-qemu.sh" "$iso" 30 "$log"
status=$?
set -e

if [ "$status" -ne 0 ] && [ "$status" -ne 124 ]; then
  echo "wifi-sim-check: QEMU failed with status $status" >&2
  cat "$log" >&2
  exit 1
fi

if grep -q "PANIC:" "$log"; then
  echo "wifi-sim-check: panic during boot" >&2
  cat "$log" >&2
  exit 1
fi

for marker in \
  "atto: wifi-sim ready" \
  "atto: wifi scan" \
  "atto: wifi-sim scan ap ssid=atto-open" \
  "atto: wifi-sim scan ok" \
  "atto: wifi connect ssid=atto-open" \
  "atto: wifi-sim connect ok ssid=atto-open" \
  "atto: wifi dhcp wlan0" \
  "atto: wifi-sim dhcp ok ip=" \
  "atto: wifi-sim dns ok" \
  "atto: wifi-sim ping ok" \
  "atto: wifi-sim tcp echo ok" \
  "atto: wifi-sim disappear trigger" \
  "atto: wifi-sim disappear ok" \
  "atto: wifi-sim reconnect ok ssid=atto-open" \
  "atto: wifi-sim radio stats tx=" \
  "atto: wifi-sim selftest PASS"; do
  if ! grep -q "$marker" "$log"; then
    echo "wifi-sim-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

ap_count=$(grep -c "atto: wifi-sim scan ap ssid=atto-open" "$log" || true)
if [ "$ap_count" -lt 2 ]; then
  echo "wifi-sim-check: expected >=2 scan AP markers, got $ap_count" >&2
  cat "$log" >&2
  exit 1
fi

echo "wifi-sim-check: passed"
