#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
  echo "usage: $0 <atto.iso> [boot|panic|exception]" >&2
  exit 2
fi

iso=$1
mode=${2:-boot}
log=$(mktemp)
trap 'rm -f "$log"' EXIT HUP INT TERM

# CI runners are slower than a developer machine and the initramfs keeps
# growing, so allow the caller to widen the boot window without changing the
# default for local runs.
timeout_seconds=${ATTO_SMOKE_TIMEOUT:-10}

set +e
"$(dirname "$0")/run-qemu.sh" "$iso" "$timeout_seconds" "$log"
status=$?
set -e

if [ "$status" -ne 0 ] && [ "$status" -ne 124 ]; then
  echo "smoke: QEMU failed with status $status" >&2
  cat "$log" >&2
  exit 1
fi

if ! grep -q "atto: booted" "$log"; then
  echo "smoke: boot marker missing" >&2
  cat "$log" >&2
  exit 1
fi

case "$mode" in
boot)
  if grep -q "PANIC:" "$log"; then
    echo "smoke: unexpected panic during boot" >&2
    cat "$log" >&2
    exit 1
  fi
  if ! grep -q "atto# " "$log"; then
    echo "smoke: shell prompt missing" >&2
    cat "$log" >&2
    exit 1
  fi
  if ! grep -q "atto: iwl8265 not found (expected 8086:24fd)" "$log"; then
    echo "smoke: iwl8265 probe marker missing (driver not built?)" >&2
    cat "$log" >&2
    exit 1
  fi
  ;;
panic)
  if ! grep -q "PANIC: panic self-test" "$log"; then
    echo "smoke: panic marker missing" >&2
    cat "$log" >&2
    exit 1
  fi
  ;;
exception)
  if ! grep -q "PANIC: exception 14 (page fault)" "$log"; then
    echo "smoke: exception marker missing" >&2
    cat "$log" >&2
    exit 1
  fi
  ;;
*)
  echo "smoke: unknown mode: $mode" >&2
  exit 2
  ;;
esac

echo "smoke: $mode test passed"
