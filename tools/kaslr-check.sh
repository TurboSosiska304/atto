#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
  echo "usage: $0 <atto.iso> [runs]" >&2
  exit 2
fi

iso=$1
runs=${2:-3}
first=""
varied=0
index=0

while [ "$index" -lt "$runs" ]; do
  log=$(mktemp)
  trap 'rm -f "$log"' EXIT HUP INT TERM

  set +e
  "$(dirname "$0")/run-qemu.sh" "$iso" 10 "$log"
  status=$?
  set -e

  if [ "$status" -ne 0 ] && [ "$status" -ne 124 ]; then
    echo "kaslr-check: QEMU failed with status $status" >&2
    cat "$log" >&2
    exit 1
  fi

  line=$(grep 'atto: kaslr ' "$log" || true)
  if [ -z "$line" ]; then
    echo "kaslr-check: KASLR marker missing" >&2
    cat "$log" >&2
    exit 1
  fi

  echo "$line"

  if [ -z "$first" ]; then
    first=$line
  elif [ "$line" != "$first" ]; then
    varied=1
  fi

  rm -f "$log"
  index=$((index + 1))
done

if [ "$varied" -ne 1 ]; then
  echo "kaslr-check: slide did not vary across $runs boots" >&2
  exit 1
fi

echo "kaslr-check: passed"
