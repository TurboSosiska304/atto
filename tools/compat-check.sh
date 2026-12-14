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
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
fail=0

run_check() {
  name=$1
  shift
  printf 'compat-check: running %s...\n' "$name"
  if "$@"; then
    printf 'compat-check: %-16s PASS\n' "$name"
  else
    rc=$?
    printf 'compat-check: %-16s FAIL (exit %s)\n' "$name" "$rc" >&2
    fail=1
  fi
}

printf 'compat-check: utility compatibility suite\n'
printf 'compat-check: %-16s %s\n' "UTILITY" "STATUS"
printf 'compat-check: %-16s %s\n' "----------------" "------"

run_check dash "$dir/dash-check.sh" "$iso"
run_check toybox "$dir/toybox-check.sh" "$iso"
run_check fsck_msdosfs "$dir/fsck-msdosfs-check.sh" "$iso"

printf 'compat-check: %-16s %s\n' "----------------" "------"
if [ "$fail" -ne 0 ]; then
  echo "compat-check: FAILED" >&2
  exit 1
fi

echo "compat-check: passed"
