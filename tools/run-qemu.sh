#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -lt 1 ] || [ "$#" -gt 3 ]; then
  echo "usage: $0 <atto.iso> [timeout-seconds] [log-file]" >&2
  exit 2
fi

iso=$1
timeout_seconds=${2:-10}
log=${3:-}
smp=${ATTO_QEMU_SMP:-1}

if ! command -v qemu-system-x86_64 >/dev/null 2>&1; then
  echo "run-qemu: qemu-system-x86_64 not found" >&2
  exit 1
fi

if [ -n "$log" ]; then
  exec >"$log" 2>&1
fi

exec timeout "$timeout_seconds" qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -smp "$smp" \
  -m 2G \
  -cdrom "$iso" \
  -boot d \
  -serial stdio \
  -monitor none \
  -display none \
  -no-reboot
