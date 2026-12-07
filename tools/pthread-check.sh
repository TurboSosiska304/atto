#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

usage() {
  echo "usage: $0 <atto.iso> [smp-cpus]" >&2
  exit 2
}

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
  usage
fi

iso=$1
smp=4
if [ "$#" -eq 2 ]; then
  smp=$2
fi

case "$smp" in
  1|2|4|8) ;;
  *) usage ;;
esac

log=$(mktemp)
cleanup() {
  rm -f "$log"
}
trap cleanup EXIT HUP INT TERM

{
  sleep 3
  printf 'pthreadtest\r'
  sleep 4
  printf 'exit\r'
} | ATTO_QEMU_SMP="$smp" "$(dirname "$0")/run-qemu.sh" "$iso" 40 "$log" || true

for marker in \
  "atto: smp online=$smp/$smp" \
  "pthread ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "pthread-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

if grep -q "PANIC:" "$log"; then
  echo "pthread-check: panic observed" >&2
  cat "$log" >&2
  exit 1
fi

echo "pthread-check: smp=$smp passed"
