#!/usr/bin/env bash
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -euo pipefail

usage() {
  echo "usage: $0 [serial-log]" >&2
  echo "  With no args: detect 8265 and print skip/pass instructions." >&2
  echo "  With serial-log: verify stage-A markers in a captured boot log." >&2
}

if [ "${1:-}" = "-h" ] || [ "${1:-}" = "--help" ]; then
  usage
  exit 0
fi

if ! command -v lspci >/dev/null 2>&1; then
  echo "wifi-check: SKIP: lspci not found (cannot detect 8086:24fd)" >&2
  exit 0
fi

if ! lspci -nn | grep -qi '8086:24fd'; then
  echo "wifi-check: SKIP: Intel 8265 (8086:24fd) not present; no fake pass" >&2
  exit 0
fi

echo "wifi-check: Intel 8265 (8086:24fd) detected"
lspci -nnv | sed -n '/8086:24fd/,/^$/p' || true

log="${1:-}"
if [ -z "$log" ]; then
  echo "wifi-check: device present. Boot atto on the X1 and capture serial log, then run:" >&2
  echo "  $0 /path/to/serial.log" >&2
  exit 2
fi

if [ ! -f "$log" ]; then
  echo "wifi-check: log not found: $log" >&2
  exit 2
fi

for marker in \
  "atto: iwl8265 pci " \
  "id=8086:24fd" \
  "atto: iwl8265 bar0 mapped" \
  "atto: iwl8265 diag hw_rev=" \
  "atto: iwl8265 rings cmd="; do
  if ! grep -q "$marker" "$log"; then
    echo "wifi-check: missing marker: $marker" >&2
    exit 1
  fi
done

if grep -q "atto: iwl8265 firmware parsed" "$log"; then
  echo "wifi-check: firmware parse marker present"
else
  echo "wifi-check: note: firmware parse marker not present (firmware may not be embedded)" >&2
fi

if grep -q "atto: iwl8265: firmware-to-device load deferred pending X1 validation" "$log"; then
  echo "wifi-check: deferred-load marker present (expected for stage A)"
fi

echo "wifi-check: stage-A markers OK"
