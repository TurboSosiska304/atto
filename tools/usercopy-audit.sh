#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"

fail=0

echo "== usercopy audit =="
echo "Checking for direct user-pointer dereferences outside copy helpers..."

# Raw user-pointer dereferences in syscall.c (should be none; all access goes
# through validated copy paths under stac/clac).
hits=$(rg -n '\*\((uint32_t|uint64_t|int|long|unsigned) \*\)(user_|addr|dst|src|buffer|status|name|path)' \
  arch/x86_64/kernel/syscall.c || true)
if [ -n "$hits" ]; then
  echo "FAIL: possible direct user dereference in syscall.c:" >&2
  echo "$hits" >&2
  fail=1
fi

# copy_user_string must bound against USER_ADDRESS_LIMIT.
if ! rg -q 'USER_ADDRESS_LIMIT - \(uintptr_t\)source' arch/x86_64/kernel/syscall.c; then
  echo "FAIL: copy_user_string missing user-limit bound" >&2
  fail=1
fi

# stac/clac pairing is manual; list sites for review.
echo "stac sites (review that each has a preceding range check):"
rg -n 'cpu_stac\(\);' arch/x86_64/kernel/syscall.c kernel/sched.c || true

echo "Intentional direct user accesses (documented):"
cat <<'EOF'
- arch/x86_64/kernel/syscall.c:copy_user_string() copies bytes from a
  user string after validating the start address and bounding by
  USER_ADDRESS_LIMIT; runs under stac/clac.
- arch/x86_64/kernel/syscall.c: syscall handlers copy user buffers/structs
  with memcpy after valid_user_pointer()/range checks, under stac/clac.
- kernel/sched.c:copy_to_user()/copy_from_user() are the signal-frame copy
  helpers; they validate range and run under stac/clac.
- kernel/sched.c:task_clone_current() writes CLONE_PARENT_SETTID/CHILD_SETTID
  words and clear_child_tid after USER_ADDRESS_LIMIT range checks, under
  stac/clac. Invalid pointers are ignored (safe no-op) to avoid kernel
  corruption.
- kernel/sched.c:task_exit_thread() clears clear_child_tid after range check,
  under stac/clac, then wakes futex.
- arch/x86_64/kernel/user.c: user program/stack setup copies into mapped user
  pages via the kernel direct map (not user pointers); no stac needed.
EOF

if [ "$fail" -ne 0 ]; then
  exit 1
fi

echo "usercopy-audit: ok"
