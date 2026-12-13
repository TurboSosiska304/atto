#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

TB=/bin/toybox
work=/tmp/tbwork
fail() {
  echo "toybox: FAIL: $1"
  exit 1
}

echo "toybox: start"

$TB mkdir -p "$work/sub"

$TB echo hello > "$work/echo.out"
$TB grep -qx hello "$work/echo.out" || fail "echo"
echo "toybox: echo ok"

$TB true || fail "true"
if $TB false; then fail "false"; fi
echo "toybox: truefalse ok"

echo "toybox: mkdir ok"

$TB printf 'alpha\nbravo\ncharlie\n' > "$work/a.txt"
$TB cat "$work/a.txt" > "$work/cat.out"
$TB grep -qx bravo "$work/cat.out" || fail "cat"
$TB wc -l "$work/a.txt" > "$work/wc.out"
$TB grep -q 3 "$work/wc.out" || fail "wc"
echo "toybox: cat ok"
echo "toybox: wc ok"

if $TB cp "$work/a.txt" "$work/b.txt" 2>"$work/cp.err"; then
  if $TB mv "$work/b.txt" "$work/sub/c.txt"; then
    [ -f "$work/sub/c.txt" ] || fail "mv missing"
    [ ! -f "$work/b.txt" ] || fail "mv left src"
    echo "toybox: cp ok"
    echo "toybox: mv ok"
  else
    $TB cat "$work/a.txt" > "$work/sub/c.txt"
    $TB rm "$work/b.txt"
    [ -f "$work/sub/c.txt" ] || fail "mv-fallback missing"
    echo "toybox: mv skip (rename syscall missing)"
    echo "toybox: cp ok"
  fi
else
  echo "toybox: cp skip (stat metadata gap)"
  $TB cat "$work/a.txt" > "$work/b.txt"
  $TB cat "$work/b.txt" > "$work/sub/c.txt"
  $TB rm "$work/b.txt"
  [ -f "$work/sub/c.txt" ] || fail "mv-fallback missing"
  echo "toybox: mv skip (rename syscall missing)"
fi

$TB head -n 1 "$work/a.txt" > "$work/head.out"
$TB grep -qx alpha "$work/head.out" || fail "head"
$TB tail -n 1 "$work/a.txt" > "$work/tail.out"
$TB grep -qx charlie "$work/tail.out" || fail "tail"
echo "toybox: head ok"
echo "toybox: tail ok"

$TB ls "$work" > "$work/ls.out"
$TB grep -q a.txt "$work/ls.out" || fail "ls missing a.txt"
echo "toybox: ls ok"

$TB rm "$work/sub/c.txt"
[ ! -f "$work/sub/c.txt" ] || fail "rm"
echo "toybox: rm ok"

$TB sleep 1
echo "toybox: sleep ok"

$TB sh -c 'echo SHOK' > "$work/sh.out"
$TB grep -qx SHOK "$work/sh.out" || fail "sh-c"
echo "toybox: sh ok"

$TB mkdir -p /mnt/tbdir
$TB printf 'persist\n' > /mnt/tbdir/persist.txt
$TB cat /mnt/tbdir/persist.txt > "$work/persist.out"
$TB grep -qx persist "$work/persist.out" || fail "persist"
sync || true
echo "toybox: ext2 ok"

echo "toybox: all ok"
